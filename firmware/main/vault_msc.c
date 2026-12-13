#include "vault_msc.h"
#include "vault_drive.h"
#include "vault_storage.h"
#include "vault_runtime.h"
#include "vault_config.h"
#ifdef ESP_PLATFORM
#include "status_led.h"
#endif
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_timer.h"
#include "esp_log.h"
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif
#include "tusb.h"
#include <string.h>
#include <stdio.h>

/* Cached drive writes are committed after this long without a new write. */
#define FLUSH_IDLE_US 1000000

static bool s_worker, s_changed, s_flusher;
/* Write block chosen at the last connect; reapplied when the host reloads media. */
static bool s_read_only, s_reload_allowed;
void vault_msc_end_session(void) {
    s_reload_allowed = false;
    s_changed = false;
}
static int64_t s_last_write;
static uint32_t s_reads,s_writes,s_errors,s_error_lba,s_error_size,s_max_ms;
static uint64_t s_read_bytes,s_write_bytes,s_read_us,s_write_us;
static int s_error_code;
size_t vault_msc_diagnostics(char *out,size_t size) {
    if(!out || !size)return 0;
    vault_drive_stats_t st;vault_drive_get_stats(&st);
    /* Free internal RAM, its largest free block and free PSRAM; zero in host tests. */
    unsigned long heap_int=0,heap_int_max=0,heap_psram=0;
#ifdef ESP_PLATFORM
    heap_int=heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
    heap_int_max=heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
    heap_psram=heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
#endif
    /* rd/wr: bytes moved and time spent inside the USB read/write callbacks.
     * commit*: write-cache commits (encrypt, journal, apply phases); waits:
     * host writes that waited for a background commit. */
    int n=snprintf(out,size,"ready=%u ro=%u reads=%lu writes=%lu errors=%lu error_lba=%lu error_bytes=%lu error=%d max_ms=%lu stage=%s"
        " rd_kib=%lu rd_ms=%lu wr_kib=%lu wr_ms=%lu commits=%lu commit_kib=%lu commit_ms=%lu encrypt_ms=%lu journal_ms=%lu"
        " apply_ms=%lu last_commit_ms=%lu max_commit_ms=%lu waits=%lu wait_ms=%lu cache_kib=%lu background=%u"
        " cluster=%lu fat_kib=%lu aligned=%u segments=%lu ahead_kib=%lu ahead_decrypted=%lu ahead_hits=%lu heap_int=%lu heap_int_max=%lu heap_psram=%lu",
        vault_drive_ready(),vault_drive_read_only(),(unsigned long)s_reads,(unsigned long)s_writes,(unsigned long)s_errors,
        (unsigned long)s_error_lba,(unsigned long)s_error_size,s_error_code,
        (unsigned long)s_max_ms,vault_drive_last_error(),
        (unsigned long)(s_read_bytes/1024),(unsigned long)(s_read_us/1000),
        (unsigned long)(s_write_bytes/1024),(unsigned long)(s_write_us/1000),
        (unsigned long)st.commits,(unsigned long)st.commit_blocks*4,(unsigned long)st.commit_ms,
        (unsigned long)st.encrypt_ms,(unsigned long)st.journal_ms,(unsigned long)st.apply_ms,
        (unsigned long)st.last_commit_ms,(unsigned long)st.max_commit_ms,(unsigned long)st.waits,(unsigned long)st.wait_ms,
        (unsigned long)st.cache_blocks*4,st.background,(unsigned long)st.cluster_bytes,(unsigned long)st.fat_kib,
        st.aligned,(unsigned long)st.segments,(unsigned long)st.ahead_cap*4,(unsigned long)st.ahead_blocks,
        (unsigned long)st.ahead_hits,
        heap_int,heap_int_max,heap_psram);
    return n<0?0:(size_t)n<size?(size_t)n:size-1;
}
#ifdef ESP_PLATFORM
/* Background committer: commits a full write cache while the host keeps
 * writing into the second one. It takes only the drive's I/O lock, never
 * the runtime gate. Host tests drive vault_drive_commit_run() directly. */
static SemaphoreHandle_t s_io,s_done;
static TaskHandle_t s_committer;
static void io_lock(void) { xSemaphoreTake(s_io,portMAX_DELAY); }
static void io_unlock(void) { xSemaphoreGive(s_io); }
static void commit_kick(void) { xTaskNotifyGive(s_committer); }
static void commit_wait(void) { xSemaphoreTake(s_done,portMAX_DELAY); }
static const vault_drive_async_t s_async_ops={io_lock,io_unlock,commit_kick,commit_wait};
static TaskHandle_t s_prefetcher;
static void prefetch_kick(void) { xTaskNotifyGive(s_prefetcher); }
static void prefetch_task(void *arg) {
    for(;;) {
        ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
        vault_drive_prefetch_run();
    }
}
static void commit_task(void *arg) {
    for(;;) {
        ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
        vault_drive_commit_run();
        xSemaphoreGive(s_done);
    }
}
/* Before the first drive open; without it commits stay inline. */
static void start_committer(void) {
    if(s_committer || vault_drive_ready())return;
    s_io=xSemaphoreCreateMutex();s_done=xSemaphoreCreateBinary();
    if(!s_io || !s_done) return;
    if(xTaskCreate(commit_task,"usb_drive_commit",6144,NULL,4,&s_committer)!=pdPASS) { s_committer=NULL;return; }
    vault_drive_set_async(&s_async_ops);
#if !defined(CONFIG_VAULT_DRIVE_PREFETCH_BLOCKS) || CONFIG_VAULT_DRIVE_PREFETCH_BLOCKS > 0
    /* Same priority as the committer, below the TinyUSB task, so a host
     * callback waiting for the I/O lock gets it as soon as one block is done. */
    if(xTaskCreate(prefetch_task,"usb_drive_ahead",4096,NULL,4,&s_prefetcher)==pdPASS)
        vault_drive_set_prefetch(prefetch_kick);
    else s_prefetcher=NULL; /* reads stay synchronous */
#endif
}
#endif
static esp_err_t flush_drive(void) {
    int64_t started=esp_timer_get_time();
    esp_err_t err=vault_drive_flush();
    int64_t elapsed=esp_timer_get_time()-started;
    if(elapsed>=250000)
        ESP_LOGW("vault_msc","Slow USB cache flush: %lld ms (err %d)",
                 (long long)(elapsed/1000),(int)err);
    return err;
}
bool vault_msc_exported(void) { return vault_storage_is_unlocked() && vault_drive_ready(); }
bool vault_msc_busy(void) { return s_worker; }
bool vault_msc_read_only(void) { return vault_msc_exported() && vault_drive_read_only(); }
static bool enabled(void) { vault_config_t cfg;vault_config_get(&cfg);return cfg.usb_enabled; }
static void create_task(void *arg) {
    unsigned batch=0;
    for(;;) {
        vault_runtime_enter();
        bool active=vault_storage_is_unlocked() && vault_drive_creating();
        esp_err_t err=active?vault_drive_create_step():ESP_ERR_INVALID_STATE;
        bool done=err!=ESP_OK || !vault_drive_creating();
        if(done) { s_worker=false;s_changed=vault_drive_ready(); }
        else vault_runtime_touch(); /* Creation is useful activity. */
        vault_runtime_leave();
        if(done) break;
        if(++batch%16==0) vTaskDelay(pdMS_TO_TICKS(1));
    }
    vTaskDelete(NULL);
}
static void flush_task(void *arg) {
    for(;;) {
        vTaskDelay(pdMS_TO_TICKS(250));
        vault_runtime_enter();
        /* Hands idle writes to the committer and collects finished commits.
         * On failure the drive closes and Windows sees no medium. */
        if(vault_drive_ready() && vault_drive_dirty() && esp_timer_get_time()-s_last_write>=FLUSH_IDLE_US)
            (void)vault_drive_idle_flush();
        vault_runtime_leave();
    }
}
/* The drive is exported only from here (web "Enable SD card drive"), never
 * implicitly on unlock. */
esp_err_t vault_msc_connect(bool read_only) {
    if(!enabled()) { vault_drive_note_error("connect_usb_disabled");return ESP_ERR_INVALID_STATE; }
    if(!vault_storage_is_unlocked()) { vault_drive_note_error("connect_locked");return ESP_ERR_INVALID_STATE; }
    if(s_worker) { vault_drive_note_error("connect_creating");return ESP_ERR_INVALID_STATE; }
    if(!s_flusher) s_flusher=xTaskCreate(flush_task,"usb_drive_flush",4096,NULL,4,NULL)==pdPASS;
    if(!s_flusher) { vault_drive_note_error("connect_flush_task");return ESP_ERR_NO_MEM; }
#ifdef ESP_PLATFORM
    start_committer();
#endif
    /* The host caches write protection at mount; changing it needs an eject. */
    if(vault_drive_ready()) return vault_drive_read_only()==read_only?ESP_OK:ESP_ERR_NOT_SUPPORTED;
    bool create=!vault_drive_exists();
    int64_t started = esp_timer_get_time();
    esp_err_t err=vault_storage_drive_open(create);
    ESP_LOGI("vault_msc", "USB image %s prepared in %lld ms (read-only=%u, err=%d)",
             create ? "creation" : "open", (long long)((esp_timer_get_time() - started) / 1000),
             read_only, (int)err);
    if(err!=ESP_OK) return err;
    s_read_only=read_only;vault_drive_set_read_only(read_only);
    if(create) {
        s_worker=true;
        if(xTaskCreate(create_task,"usb_drive_create",4096,NULL,4,NULL)!=pdPASS) {
            s_worker=false;vault_drive_close();vault_drive_note_error("connect_create_task");return ESP_ERR_NO_MEM;
        }
    } else s_changed=true;
    s_reload_allowed = true;
    return ESP_OK;
}
/* Replace esp_tinyusb's physical-medium ownership hooks. The physical SD FAT
 * stays mounted by this app; USB can only reach the encrypted image below. */
void msc_storage_mount_to_usb(void) { }
void msc_storage_mount_to_app(void) {
    vault_runtime_enter();
    if(!s_worker) vault_drive_close();
    vault_runtime_leave();
}
uint8_t tud_msc_get_maxlun_cb(void) { return 1; }
void tud_msc_inquiry_cb(uint8_t lun,uint8_t vendor[8],uint8_t product[16],uint8_t rev[4]) {
    memcpy(vendor,"ESP32   ",8);memcpy(product,"Encrypted Vault ",16);memcpy(rev,"0101",4);
}
static bool medium(uint8_t lun) {
    if(lun || !vault_msc_exported()) { tud_msc_set_sense(lun,SCSI_SENSE_NOT_READY,0x3a,0);return false; }
    return true;
}
bool tud_msc_test_unit_ready_cb(uint8_t lun) {
    vault_runtime_enter();
    bool ready=medium(lun);
    if(ready && s_changed) { s_changed=false;tud_msc_set_sense(lun,SCSI_SENSE_UNIT_ATTENTION,0x28,0);ready=false; }
    vault_runtime_leave();return ready;
}
void tud_msc_capacity_cb(uint8_t lun,uint32_t *count,uint16_t *size) {
    vault_runtime_enter();*size=512;*count=medium(lun)?vault_drive_sector_count():0;vault_runtime_leave();
}
/* False sets the write-protect bit in MODE SENSE and makes TinyUSB reject
 * WRITE(10) with DATA PROTECT, so the host mounts the volume read-only. */
bool tud_msc_is_writable_cb(uint8_t lun) {
    vault_runtime_enter();bool ok=medium(lun) && !vault_drive_read_only();vault_runtime_leave();return ok;
}
static int32_t transfer(uint8_t lun,uint32_t lba,uint32_t offset,void *buffer,uint32_t size,bool write) {
    int64_t started=esp_timer_get_time();
    vault_runtime_enter();
    esp_err_t err=ESP_ERR_INVALID_STATE;
    if(medium(lun)) {
        uint64_t address=(uint64_t)lba*512+offset;
        err=write?vault_drive_write(address,buffer,size):vault_drive_read(address,buffer,size);
        if(err==ESP_OK) { vault_runtime_touch();if(write)s_last_write=esp_timer_get_time(); }
        else if(err==ESP_ERR_NOT_SUPPORTED) tud_msc_set_sense(lun,SCSI_SENSE_DATA_PROTECT,0x27,0); /* write protected */
        else tud_msc_set_sense(lun,err==ESP_ERR_INVALID_ARG?SCSI_SENSE_ILLEGAL_REQUEST:SCSI_SENSE_MEDIUM_ERROR,
                               err==ESP_ERR_INVALID_ARG?0x21:0x11,0);
    }
    int64_t elapsed=esp_timer_get_time()-started;
    if(write)s_writes++;else s_reads++;
#ifdef ESP_PLATFORM
    vault_status_led_activity(write);
#endif
    if(err==ESP_OK) {
        if(write) { s_write_bytes+=size;s_write_us+=elapsed; }
        else { s_read_bytes+=size;s_read_us+=elapsed; }
    }
    if(err!=ESP_OK && err!=ESP_ERR_NOT_SUPPORTED) { /* refused writes are not device errors */
        /* Preserve the first failure; later no-medium responses are fallout. */
        if(!s_errors) { s_error_lba=lba;s_error_size=size;s_error_code=err; }
        s_errors++;
    }
    if(elapsed/1000>s_max_ms)s_max_ms=elapsed/1000;
    vault_runtime_leave();
    if(elapsed>=250000)
        ESP_LOGW("vault_msc","Slow USB %s: LBA %lu offset %lu bytes %lu took %lld ms (err %d)",
                 write?"write":"read",(unsigned long)lba,(unsigned long)offset,
                 (unsigned long)size,(long long)(elapsed/1000),(int)err);
    return err==ESP_OK?(int32_t)size:-1;
}
int32_t tud_msc_read10_cb(uint8_t lun,uint32_t lba,uint32_t offset,void *buffer,uint32_t size) {
    return transfer(lun,lba,offset,buffer,size,false);
}
int32_t tud_msc_write10_cb(uint8_t lun,uint32_t lba,uint32_t offset,uint8_t *buffer,uint32_t size) {
    return transfer(lun,lba,offset,buffer,size,true);
}
bool tud_msc_start_stop_cb(uint8_t lun,uint8_t power,bool start,bool eject) {
    vault_runtime_enter();bool ok=!lun;
    if (ok && eject && !start) {
        ok = !vault_drive_ready() || flush_drive() == ESP_OK;
        vault_drive_close();
        if (!ok) tud_msc_set_sense(lun, SCSI_SENSE_MEDIUM_ERROR, 0x0c, 0);
    }
    if(ok && eject && start && !vault_drive_ready()) {
        ok=enabled() && s_reload_allowed && vault_storage_is_unlocked() &&
           vault_storage_drive_open(false)==ESP_OK;
        if(ok) { vault_drive_set_read_only(s_read_only);s_changed=true; }
    }
    vault_runtime_leave();return ok;
}
int32_t tud_msc_scsi_cb(uint8_t lun,const uint8_t cmd[16],void *buffer,uint16_t size) {
    /* SYNCHRONIZE CACHE commits the RAM write cache before succeeding. */
    if(cmd[0]==0x35) {
        vault_runtime_enter();bool ok=medium(lun) && flush_drive()==ESP_OK;vault_runtime_leave();
        if(!ok) tud_msc_set_sense(lun,SCSI_SENSE_MEDIUM_ERROR,0x0c,0);
        return ok?0:-1;
    }
    tud_msc_set_sense(lun,SCSI_SENSE_ILLEGAL_REQUEST,0x20,0);return -1;
}
