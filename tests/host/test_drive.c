#include <assert.h>
#include "vault_drive.c"
#include "vault_msc.h"
#include "vault_runtime.h"
#include "vault_config.h"
#include "tusb.h"
extern int64_t host_time;
static unsigned stop_at;
bool vault_drive_test_stop(unsigned stage) { if(stage==stop_at){stop_at=0;return true;}return false; }
static uint32_t get32(const uint8_t *p) { return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
static void flip(const char *path,long pos) {
    FILE *fp=fopen(path,"r+b");assert(fp);assert(fseek(fp,pos,SEEK_SET)==0);
    int c=fgetc(fp);assert(c!=EOF);assert(fseek(fp,pos,SEEK_SET)==0);assert(fputc(c^1,fp)!=EOF);assert(fclose(fp)==0);
}
static bool vault_drive_test_card_has(uint32_t block) { /* reads the card map, bypassing caches */
    io_lock();s_map_cached=false;uint8_t tmp[4096];bool on=false;
    if(load_block(block,tmp)==ESP_OK) on=bit(s->map,block%SEGMENT_BLOCKS);
    io_unlock();return on;
}
/* Background commits run here instead of in a committer task: wait() is
 * where the real committer would finish, so it runs the commit itself. */
static unsigned bg_waits;
static void bg_nop(void) {}
static void bg_wait(void) { bg_waits++;vault_drive_commit_run(); }
static const vault_drive_async_t bg_ops={bg_nop,bg_nop,bg_nop,bg_wait};
static void bg_block(uint8_t *b,uint32_t block,unsigned gen) { for(unsigned i=0;i<4096;i++)b[i]=(uint8_t)(block*7+i*13+gen*101); }
static void bg_check(uint32_t block,unsigned gen) {
    static uint8_t want[4096],got[4096];bg_block(want,block,gen);
    assert(vault_drive_read((uint64_t)block*4096,got,4096)==ESP_OK && !memcmp(want,got,4096));
}
static void bg_put(uint32_t block,unsigned gen) {
    static uint8_t b[4096];bg_block(b,block,gen);assert(vault_drive_write((uint64_t)block*4096,b,4096)==ESP_OK);
}
/* Read-ahead runs here when the test calls vault_drive_prefetch_run(). */
static unsigned pf_kicks;
static void pf_kick(void) { pf_kicks++; }
int main(void) {
    assert(initial_cluster_sectors(262144)==1);
    assert(initial_cluster_sectors(1048576)==8);
    assert(initial_cluster_sectors(8388607)==8);
    assert(initial_cluster_sectors(8388608)==64);
    assert(initial_cluster_sectors(121376768)==64);
    assert(initial_cluster_sectors(242753536)==64);
    assert(vault_runtime_init()==ESP_OK && vault_config_init()==ESP_OK && vault_storage_init()==ESP_OK);
    assert(vault_storage_create("123456")==ESP_OK);
    assert(vault_storage_drive_open(true)==ESP_OK && vault_drive_creating());
    assert(vault_drive_create_step()==ESP_OK && vault_drive_ready());
    assert(vault_drive_sector_count()==262144);
    uint8_t data[8192],out[8192];for(unsigned i=0;i<sizeof(data);i++)data[i]=(i*37+19)%256;
    assert(vault_drive_read(0,out,512)==ESP_OK && out[510]==0x55 && out[511]==0xaa && !memcmp(out+82,"FAT32   ",8));
    uint32_t fat=get32(out+36),spc=out[13],sectors=get32(out+32);
    assert(sectors==262144 && (sectors-32-2*fat)/spc>=65525);
    assert(vault_drive_read(512,out,512)==ESP_OK && get32(out)==0x41615252 && get32(out+484)==0x61417272);
    assert(vault_drive_read(32*512,out,512)==ESP_OK && get32(out)==0x0ffffff8 && get32(out+8)==0x0fffffff);
    /* Export only synthetic test data for an independent FAT checker. */
    FILE *image=fopen(VAULT_MOUNT_POINT "/host-volume.img","wb");assert(image);
    assert(fseek(image,(long)sectors*512-1,SEEK_SET)==0 && fputc(0,image)!=EOF);
    for(uint32_t b=0;b<sectors/8;b++) {
        assert(vault_drive_read((uint64_t)b*4096,out,4096)==ESP_OK);
        bool nonzero=false;for(unsigned j=0;j<4096;j++)if(out[j]){nonzero=true;break;}
        if(nonzero)assert(fseek(image,(long)b*4096,SEEK_SET)==0 && fwrite(out,1,4096,image)==4096);
    }
    assert(fclose(image)==0);
    assert(vault_drive_write(4096*100+511,data,sizeof(data))==ESP_OK);
    assert(vault_drive_read(4096*100+511,out,sizeof(out))==ESP_OK && !memcmp(data,out,sizeof(data)));
    /* More dirty blocks than the cache holds: synchronous batch flushes, a new
     * segment mid-stream, then everything survives lock/unlock. */
    uint8_t block[4096];
    for(uint32_t b=0;b<3*VAULT_DRIVE_CACHE_BLOCKS;b++) {
        memset(block,(int)(b*7+1),sizeof(block));
        assert(vault_drive_write(((uint64_t)SEGMENT_BLOCKS-VAULT_DRIVE_CACHE_BLOCKS+b)*4096,block,sizeof(block))==ESP_OK);
    }
    assert(vault_drive_dirty());
    vault_storage_lock();assert(!exists(JOURNAL) && !exists(JOURNAL ".tmp"));
    assert(vault_storage_unlock("123456")==ESP_OK && vault_storage_drive_open(false)==ESP_OK && !vault_drive_dirty());
    for(uint32_t b=0;b<3*VAULT_DRIVE_CACHE_BLOCKS;b++) {
        assert(vault_drive_read(((uint64_t)SEGMENT_BLOCKS-VAULT_DRIVE_CACHE_BLOCKS+b)*4096,block,sizeof(block))==ESP_OK);
        for(unsigned j=0;j<sizeof(block);j++) assert(block[j]==(uint8_t)(b*7+1));
    }
    /* Cross a backing-file boundary, and preserve it across lock/unlock. */
    uint64_t boundary=(uint64_t)SEGMENT_BLOCKS*4096-100;
    assert(vault_drive_write(boundary,data,512)==ESP_OK);
    vault_storage_lock();assert(!vault_drive_ready());assert(vault_drive_read(0,out,1)==ESP_ERR_INVALID_STATE);
    assert(vault_storage_unlock("123456")==ESP_OK && vault_storage_drive_open(false)==ESP_OK);
    assert(vault_drive_read(boundary,out,512)==ESP_OK && !memcmp(data,out,512));
    assert(vault_drive_read(UINT64_MAX,out,512)==ESP_ERR_INVALID_ARG);
    assert(vault_drive_write((uint64_t)sectors*512-1,data,2)==ESP_ERR_INVALID_ARG);
    /* Interrupt after the durable journal, segment update, and root update.
     * Each new unlock must replay and recover the acknowledged-intent data. */
    for(unsigned stage=1;stage<=3;stage++) {
        stop_at=stage;data[0]=stage;
        assert(vault_drive_write(4096*100,data,512)==ESP_OK && vault_drive_dirty());
        assert(vault_drive_flush()!=ESP_OK && !vault_drive_ready());
        if(stage==1) { /* Also recover a missing/truncated primary header. */
            FILE *bad=fopen(ROOT,"wb");assert(bad);fclose(bad);
        }
        assert(vault_storage_drive_open(false)==ESP_OK);
        assert(vault_drive_read(4096*100,out,512)==ESP_OK && !memcmp(data,out,512));
        assert(!exists(JOURNAL));
    }
    /* Ciphertext and allocation metadata corruption must fail closed. */
    char path[160];segment_path(path,sizeof(path),0);
    long tag_offset=(long)(101)*sizeof(record_t)+12;
    vault_drive_close();flip(path,tag_offset);
    assert(vault_storage_drive_open(false)==ESP_OK);
    assert(vault_drive_read(4096*100,out,512)!=ESP_OK && !vault_drive_ready());
    assert(!strcmp(vault_drive_last_error(),"data_auth"));
    flip(path,tag_offset);assert(vault_storage_drive_open(false)==ESP_OK);
    vault_drive_close();flip(path,12);
    assert(vault_storage_drive_open(false)==ESP_OK && vault_drive_read(4096*100,out,512)!=ESP_OK);
    assert(!strcmp(vault_drive_last_error(),"map_auth"));
    flip(path,12);assert(vault_storage_drive_open(false)==ESP_OK);
    vault_drive_close();assert(rename(path,VAULT_DIR "/segment.saved")==0);
    assert(vault_storage_drive_open(false)==ESP_OK && vault_drive_read(4096*100,out,512)!=ESP_OK);
    assert(!strcmp(vault_drive_last_error(),"map_io"));
    assert(rename(VAULT_DIR "/segment.saved",path)==0);
    assert(vault_storage_drive_open(false)==ESP_OK);
    /* Sequential reads stage several records at once. A staged block rewritten
     * and flushed later must be served from the new data, never stale ciphertext. */
    for(uint32_t b=0;b<20;b++) { memset(block,(int)(0xa0+b),sizeof(block));assert(vault_drive_write((1000ULL+b)*4096,block,4096)==ESP_OK); }
    assert(vault_drive_flush()==ESP_OK);
    for(int pass=0;pass<2;pass++) {
        unsigned before=s_test_fetches;
        for(uint32_t b=0;b<20;b++) {
            assert(vault_drive_read((1000ULL+b)*4096,block,4096)==ESP_OK);
            for(unsigned j=0;j<4096;j++) assert(block[j]==(uint8_t)(0xa0+b));
        }
        /* map + first block, then whole stages of following records */
        unsigned per=VAULT_DRIVE_STAGE_BYTES/sizeof(record_t),expect=2+(19+per-1)/per;
        assert(s_test_fetches-before<=expect);
        if(per>1) assert(s_test_fetches-before<10);
    }
    for(uint32_t b=0;b<4;b++) assert(vault_drive_read((1000ULL+b)*4096,block,4096)==ESP_OK); /* stage 1000.. */
    memset(block,0x5a,sizeof(block));assert(vault_drive_write(1005ULL*4096+512,block,1024)==ESP_OK);
    assert(vault_drive_read(1005ULL*4096+512,out,1024)==ESP_OK && out[0]==0x5a && out[1023]==0x5a);
    assert(vault_drive_flush()==ESP_OK);
    for(uint32_t b=4;b<8;b++) {
        assert(vault_drive_read((1000ULL+b)*4096,block,4096)==ESP_OK);
        for(unsigned j=0;j<4096;j++) assert(block[j]==(b==5 && j>=512 && j<1536?0x5a:(uint8_t)(0xa0+b)));
    }
    /* Unaligned multi-block read across staged and unstaged records. */
    assert(vault_drive_read(1002ULL*4096+100,data,8192)==ESP_OK && data[0]==0xa2 && data[8191]==0xa4);
    for(unsigned i=0;i<sizeof(data);i++)data[i]=(i*37+19)%256;
    /* Write block: the drive layer itself refuses writes; reads still work. */
    vault_drive_set_read_only(true);assert(vault_drive_read_only());
    assert(vault_drive_write(1000ULL*4096,data,512)==ESP_ERR_NOT_SUPPORTED && !vault_drive_dirty());
    assert(vault_drive_read(1000ULL*4096,block,4096)==ESP_OK && block[0]==0xa0);
    vault_drive_close();assert(!vault_drive_read_only());
    assert(vault_storage_drive_open(false)==ESP_OK);
    /* Actual MSC callbacks: capacity, ranges, lock gating, eject and idle lock. */
    uint32_t count;uint16_t size;tud_msc_capacity_cb(0,&count,&size);assert(count==sectors && size==512);
    assert(tud_msc_test_unit_ready_cb(0));assert(!tud_msc_test_unit_ready_cb(1));
    assert(tud_msc_write10_cb(0,900,0,data,512)==512);
    assert(tud_msc_read10_cb(0,900,0,out,512)==512 && !memcmp(data,out,512));
    assert(tud_msc_read10_cb(0,sectors,0,out,512)<0);
    vault_config_t cfg;vault_config_get(&cfg);cfg.auto_lock_sec=30;assert(vault_config_save(&cfg)==ESP_OK);
    host_time+=40000000;vault_runtime_poll();assert(vault_storage_is_unlocked());
    assert(tud_msc_start_stop_cb(0,0,false,true));assert(!vault_msc_exported());
    vault_runtime_poll();assert(!vault_storage_is_unlocked());
    assert(tud_msc_read10_cb(0,0,0,out,512)<0 && !tud_msc_is_writable_cb(0));
    tud_msc_capacity_cb(0,&count,&size);assert(count==0);
    /* Unlocking alone never exports the drive; only an explicit connect does. */
    assert(vault_storage_unlock("123456")==ESP_OK);
    assert(!tud_msc_test_unit_ready_cb(0) && !vault_msc_exported());
    assert(vault_msc_connect(false)==ESP_OK && !vault_msc_read_only());
    assert(!tud_msc_test_unit_ready_cb(0));assert(tud_msc_test_unit_ready_cb(0));
    /* SYNCHRONIZE CACHE commits cached writes. */
    const uint8_t sync_cmd[16]={0x35};
    assert(tud_msc_write10_cb(0,901,0,data,512)==512 && vault_drive_dirty());
    assert(tud_msc_scsi_cb(0,sync_cmd,NULL,0)==0 && !vault_drive_dirty());
    /* The mode is fixed while exported: switching needs an eject first. */
    assert(vault_msc_connect(true)==ESP_ERR_NOT_SUPPORTED && vault_msc_connect(false)==ESP_OK);
    assert(tud_msc_start_stop_cb(0,0,false,true) && !vault_msc_exported());
    /* Write block: the host sees a write-protected medium, writes are refused
     * without reaching the cache, reads still work, and refusals are not
     * counted as device errors. */
    char diag[896],diag_after[896];vault_msc_diagnostics(diag,sizeof(diag));
    assert(vault_msc_connect(true)==ESP_OK && vault_msc_read_only());
    assert(!tud_msc_test_unit_ready_cb(0));assert(tud_msc_test_unit_ready_cb(0));
    assert(!tud_msc_is_writable_cb(0));
    uint8_t other[512];memset(other,0x77,sizeof(other));
    assert(tud_msc_write10_cb(0,900,0,other,512)<0 && !vault_drive_dirty() && vault_msc_exported());
    assert(tud_msc_read10_cb(0,900,0,out,512)==512 && !memcmp(data,out,512));
    vault_msc_diagnostics(diag_after,sizeof(diag_after));
    unsigned long errors_before,errors_after;
    assert(sscanf(strstr(diag,"errors="),"errors=%lu",&errors_before)==1);
    assert(sscanf(strstr(diag_after,"errors="),"errors=%lu",&errors_after)==1);
    assert(strstr(diag_after,"ro=1") && errors_before==errors_after && strstr(diag_after," segments="));
    /* A host media reload (eject, then load) keeps the write block. */
    assert(tud_msc_start_stop_cb(0,0,false,true) && !vault_msc_exported());
    assert(tud_msc_start_stop_cb(0,0,true,true) && vault_msc_read_only() && !tud_msc_is_writable_cb(0));
    assert(tud_msc_start_stop_cb(0,0,false,true));
    /* Reconnecting read/write restores writes. */
    assert(vault_msc_connect(false)==ESP_OK && !vault_msc_read_only() && tud_msc_is_writable_cb(0));
    assert(tud_msc_start_stop_cb(0,0,false,true));
    assert(vault_storage_change_pin("123456","abcdef")==ESP_OK);
    vault_storage_lock();
    assert(vault_storage_unlock("abcdef")==ESP_OK);
    assert(!tud_msc_start_stop_cb(0,0,true,true) && !vault_msc_exported());
    assert(vault_storage_drive_open(false)==ESP_OK);
    assert(!s->dirty_plain && !s->records); /* clean open defers the write cache */
    vault_drive_set_read_only(true);
    assert(vault_drive_write(0,out,1)==ESP_ERR_NOT_SUPPORTED && !s->dirty_plain);
    assert(vault_drive_read(900*512,out,512)==ESP_OK && !memcmp(data,out,512));
    vault_drive_close();
    /* Background commits: a full cache is handed off and the host keeps
     * writing into the second one; reads and partial writes see the
     * handed-off blocks until they are on the card. */
    const uint32_t cap=VAULT_DRIVE_CACHE_BLOCKS,base=3000;
    vault_drive_set_async(&bg_ops);
    assert(vault_storage_drive_open(false)==ESP_OK);
    for(uint32_t b=0;b<cap;b++)bg_put(base+b,1);
    assert(s->dirty_count==cap && !s->commit_count && background());
    bg_put(base+cap,1); /* hands the full cache off */
    assert(s->commit_count==cap && s->dirty_count==1 && s_commit_state==COMMIT_PENDING && !vault_drive_test_card_has(base));
    bg_check(base+2,1);
    uint8_t mixed[4096];bg_block(mixed,base+3,1);memset(mixed+100,0xee,50);
    assert(vault_drive_write((uint64_t)(base+3)*4096+100,mixed+100,50)==ESP_OK); /* copy-on-write */
    uint8_t got[4096];assert(vault_drive_read((uint64_t)(base+3)*4096,got,4096)==ESP_OK && !memcmp(got,mixed,4096));
    uint8_t want[4096];bg_block(want,base+3,1);
    assert(!memcmp(find_block(s->commit_block,s->commit_plain,s->commit_count,base+3),want,4096));
    vault_drive_commit_run(); /* the committer finishes */
    assert(s_commit_state==COMMIT_OK && vault_drive_test_card_has(base));
    bg_check(base+(cap>5?5:1),1);assert(!s->commit_count); /* collected */
    assert(vault_drive_read((uint64_t)(base+3)*4096,got,4096)==ESP_OK && !memcmp(got,mixed,4096));
    /* Filling the second cache while the first is still committing waits. */
    unsigned waits=bg_waits;
    for(uint32_t b=0;b<2*cap+1;b++)bg_put(base+100+b,2);
    assert(bg_waits==waits+1);
    vault_drive_stats_t st;vault_drive_get_stats(&st);assert(st.waits==1 && st.background && st.cache_blocks==cap);
    /* Idle flush never waits for a commit in progress; once it has finished,
     * the next pass collects it and hands off the rest; the pass after that
     * collects again. */
    uint32_t rest=s->dirty_count;assert(rest);
    assert(vault_drive_idle_flush()==ESP_OK && s->commit_count==cap && s->dirty_count==rest);
    vault_drive_commit_run();
    assert(vault_drive_idle_flush()==ESP_OK && s->commit_count==rest && !s->dirty_count && vault_drive_dirty());
    vault_drive_commit_run();
    assert(vault_drive_idle_flush()==ESP_OK && !vault_drive_dirty());
    bg_put(base+3,3);bg_put(base+400,3);
    vault_drive_close();
    vault_drive_set_async(NULL);
    assert(vault_storage_drive_open(false)==ESP_OK);
    for(uint32_t b=0;b<cap+1;b++) if(b!=3)bg_check(base+b,1);
    for(uint32_t b=0;b<2*cap+1;b++)bg_check(base+100+b,2);
    bg_check(base+3,3);bg_check(base+400,3);
    vault_drive_close();
    /* A failed background commit closes the drive like an inline one; its
     * durable journal is replayed on the next open. */
    vault_drive_set_async(&bg_ops);
    assert(vault_storage_drive_open(false)==ESP_OK);
    for(uint32_t b=0;b<cap+1;b++)bg_put(base+600+b,4);
    stop_at=1;vault_drive_commit_run();assert(s_commit_state==COMMIT_FAILED);
    assert(vault_drive_read(0,got,512)!=ESP_OK && !vault_drive_ready());
    vault_drive_set_async(NULL);
    assert(vault_storage_drive_open(false)==ESP_OK && !exists(JOURNAL));
    for(uint32_t b=0;b<cap;b++)bg_check(base+600+b,4);
    vault_drive_close();
    /* Read-ahead: a second sequential read starts it; the worker decrypts the
     * following blocks and the host's next reads are served from them without
     * touching the card. Writes, random access and closing stop it, and it
     * never serves data older than a write. */
    const uint32_t W=VAULT_DRIVE_PREFETCH_BLOCKS,ra=4000;
    vault_drive_set_async(&bg_ops);vault_drive_set_prefetch(pf_kick);
    assert(vault_storage_drive_open(false)==ESP_OK);
    for(uint32_t b=0;b<W+20;b++)bg_put(ra+b,5);
    assert(vault_drive_flush()==ESP_OK && !vault_drive_dirty());
    bg_check(ra,5);assert(!s->pf_on && !s->pf);
    unsigned kicks=pf_kicks;
    bg_check(ra+1,5);assert(s->pf_on && s->pf_cap==W && s->pf_first==ra+2 && !s->pf_count && pf_kicks==kicks+1);
    vault_drive_prefetch_run();assert(s->pf_count==W);
    unsigned fetches=s_test_fetches,hits=s_stats.ahead_hits;
    for(uint32_t b=2;b<2+W;b++)bg_check(ra+b,5);
    assert(s_test_fetches==fetches && s_stats.ahead_hits==hits+W && s->pf_count==1);
    /* Past the window: read directly, then the window restarts after it. */
    bg_check(ra+2+W,5);assert(s->pf_on && s->pf_first==ra+3+W && !s->pf_count);
    vault_drive_prefetch_run();assert(s->pf_count==W);
    /* Partial reads inside the window, through the MSC callback size. */
    uint8_t part[1536],whole[4096];bg_block(whole,ra+3+W,5);
    assert(vault_drive_read((uint64_t)(ra+3+W)*4096+1000,part,sizeof(part))==ESP_OK && !memcmp(part,whole+1000,sizeof(part)));
    assert(vault_drive_read((uint64_t)(ra+3+W)*4096+2536,part,sizeof(part))==ESP_OK && !memcmp(part,whole+2536,sizeof(part)));
    assert(s->pf_on && s->pf_first==ra+3+W);
    /* A write stops it; the written block is never served stale. */
    bg_put(ra+5+W,6);assert(!s->pf_on && !s->pf_count);
    kicks=pf_kicks;bg_check(ra+4+W,5);bg_check(ra+5+W,6);bg_check(ra+6+W,5);
    assert(!s->pf_on && pf_kicks==kicks); /* not while the write cache holds data */
    vault_drive_prefetch_run();assert(!s->pf_count);
    assert(vault_drive_flush()==ESP_OK);
    bg_check(ra+4+W,5);bg_check(ra+5+W,6);assert(s->pf_on && s->pf_first==ra+6+W);
    vault_drive_prefetch_run();assert(s->pf_count);
    bg_check(ra+6+W,5);bg_check(ra+3+W,5); /* backwards: direct read, window dropped */
    assert(!s->pf_on);
    /* A write queued after a kick: the worker finds nothing to do. */
    bg_check(ra,5);bg_check(ra+1,5);assert(s->pf_on && !s->pf_count);
    bg_put(ra+2,7);vault_drive_prefetch_run();assert(!s->pf_on && !s->pf_count);
    bg_check(ra+2,7);bg_check(ra+3,5);
    /* The window ends at the end of the volume. */
    assert(vault_drive_flush()==ESP_OK);
    uint32_t last=vault_drive_sector_count()/8-1;uint8_t tail[4096];
    assert(vault_drive_read((uint64_t)(last-1)*4096,tail,4096)==ESP_OK && vault_drive_read((uint64_t)last*4096,tail,4096)==ESP_OK);
    vault_drive_prefetch_run();assert(!s->pf_count);
    vault_drive_stats_t ahead;vault_drive_get_stats(&ahead);
    assert(ahead.ahead_cap==W && ahead.ahead_blocks>=2*W && ahead.ahead_hits>=W);
    vault_drive_close();vault_drive_prefetch_run(); /* no drive: nothing to do */
    vault_drive_set_prefetch(NULL);vault_drive_set_async(NULL);
    /* Data written while read-ahead was in use survives a reopen. */
    assert(vault_storage_drive_open(false)==ESP_OK);
    bg_check(ra+2,7);bg_check(ra+5+W,6);for(uint32_t b=6;b<W+20;b++)if(b!=5+W)bg_check(ra+b,5);
    vault_drive_close();
    vault_storage_lock();puts("Encrypted SD drive checks passed (FAT32, block IO, recovery, authentication, MSC, lock/eject, background commits, read-ahead)");
}
