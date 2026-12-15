#include "vault_runtime.h"
#include "vault_config.h"
#include "vault_storage.h"
#include "vault_drive.h"
#include "status_led.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "nvs.h"
static const char *TAG = "vault_runtime";
static SemaphoreHandle_t s_mutex;
static int64_t s_activity, s_next_auth;
static uint16_t s_failures;
static bool s_auth_fault, s_auth_pending;
static uint16_t s_previous_failures;
static int64_t s_previous_deadline;

/* Consecutive failed PIN/recovery attempts survive restarts (NVS), so
 * unplugging the vault no longer clears the delay. Delay after n failures:
 * 2^n s up to 32 s for the first five, then 1, 2, 4, 8 minutes and at most
 * 15 minutes per attempt. */
#define FAIL_NS "vault_rt"
#define FAIL_KEY "auth_fail"
#define SCHEMA_KEY "auth_schema"
#define AUTH_SCHEMA_VERSION 1
static int64_t retry_delay_us(uint16_t failures) {
    if (!failures) return 0;
    if (failures <= 5) return ((int64_t)1 << failures) * 1000000;
    unsigned shift = failures - 6u;
    int64_t seconds = shift >= 4 ? 900 : 60LL << shift;
    return (seconds > 900 ? 900 : seconds) * 1000000;
}
static esp_err_t store_u16(const char *key, uint16_t value) {
    nvs_handle_t h;
    esp_err_t err = nvs_open(FAIL_NS, NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = nvs_set_u16(h, key, value);
        if (err == ESP_OK) err = nvs_commit(h);
        nvs_close(h);
    }
    if (err != ESP_OK) {
        s_auth_fault = true;
        ESP_LOGE(TAG, "Retry state persistence failed (%d); authentication disabled", (int)err);
    }
    return err;
}
static esp_err_t store_failures(void) { return store_u16(FAIL_KEY, s_failures); }
esp_err_t vault_runtime_init(void) {
    s_mutex = xSemaphoreCreateMutex();
    s_activity = esp_timer_get_time();
    s_auth_fault = true;
    s_auth_pending = false;
    s_failures = 0;
    if (!s_mutex) return ESP_ERR_NO_MEM;
    nvs_handle_t h;
    uint16_t schema = 0;
    esp_err_t err = nvs_open(FAIL_NS, NVS_READONLY, &h);
    esp_err_t schema_err = err, count_err = err;
    if (err == ESP_OK) {
        schema_err = nvs_get_u16(h, SCHEMA_KEY, &schema);
        count_err = nvs_get_u16(h, FAIL_KEY, &s_failures);
        nvs_close(h);
    }
    if (schema_err != ESP_OK && schema_err != ESP_ERR_NVS_NOT_FOUND) return schema_err;
    if (count_err != ESP_OK && count_err != ESP_ERR_NVS_NOT_FOUND) return count_err;
    if (schema_err == ESP_OK) {
        /* An initialized record with no counter or an unknown version is
         * not a fresh device. Do not synthesize a zero counter. */
        if (schema != AUTH_SCHEMA_VERSION || count_err != ESP_OK) {
            ESP_LOGE(TAG, "Retry record incomplete or unsupported; services disabled");
            return ESP_ERR_INVALID_STATE;
        }
    } else {
        /* Legacy migration: preserve an existing count. For a completely
         * absent state, retain development compatibility. Write the count
         * BEFORE the marker, so an interrupted upgrade can be retried. */
        if (count_err == ESP_ERR_NVS_NOT_FOUND) {
            s_failures = 0;
            err = store_failures();
            if (err != ESP_OK) return err;
        }
        err = store_u16(SCHEMA_KEY, AUTH_SCHEMA_VERSION);
        if (err != ESP_OK) return err;
    }
    /* This marker detects partial loss, not complete erasure or replay.
     * It is not an independently anchored enrollment record. */
    s_auth_fault = false;
    /* A restart during a delay starts that delay again from boot. */
    s_next_auth = esp_timer_get_time() + retry_delay_us(s_failures);
    if (s_failures) ESP_LOGW(TAG, "%u failed unlock attempts before restart; retry delay active", s_failures);
    return s_mutex ? ESP_OK : ESP_ERR_NO_MEM;
}
void vault_runtime_enter(void) { xSemaphoreTake(s_mutex, portMAX_DELAY); }
void vault_runtime_leave(void) { xSemaphoreGive(s_mutex); }
void vault_runtime_touch(void) { s_activity = esp_timer_get_time(); }
void vault_runtime_poll(void) {
    vault_config_t cfg;
    vault_config_get(&cfg);
    if (vault_storage_is_unlocked() && !vault_drive_ready() && cfg.auto_lock_sec &&
        esp_timer_get_time() - s_activity >= (int64_t)cfg.auto_lock_sec * 1000000) {
        vault_storage_lock();
        vault_status_led_set_state(VAULT_LED_LOCKED);
    }
}
bool vault_runtime_auth_allowed(void) {
    return !s_auth_fault && !s_auth_pending && esp_timer_get_time() >= s_next_auth;
}
bool vault_runtime_auth_fault(void) { return s_auth_fault; }
/* Commit a conservative failure BEFORE evaluating the credential. A reset
 * between this point and the result consumes the reservation. */
bool vault_runtime_auth_begin(void) {
    if (!vault_runtime_auth_allowed()) return false;
    s_previous_failures = s_failures;
    s_previous_deadline = s_next_auth;
    if (s_failures < UINT16_MAX) s_failures++;
    if (store_failures() != ESP_OK) return false;
    s_auth_pending = true;
    s_next_auth = esp_timer_get_time() + retry_delay_us(s_failures);
    return true;
}
bool vault_runtime_auth_result(bool accepted) {
    if (s_auth_fault || !s_auth_pending) return false;
    s_auth_pending = false;
    if (!accepted) {
        s_next_auth = esp_timer_get_time() + retry_delay_us(s_failures);
        return true; /* reservation already persisted */
    }
    s_failures = 0;
    if (store_failures() != ESP_OK) return false;
    s_next_auth = 0;
    return true;
}
/* Only for operations known not to have evaluated a credential, e.g. an
 * absent recovery record or creation of a new vault. Never refund uncertainty. */
bool vault_runtime_auth_cancel(void) {
    if (s_auth_fault || !s_auth_pending) return false;
    s_auth_pending = false;
    s_failures = s_previous_failures;
    if (store_failures() != ESP_OK) return false;
    s_next_auth = s_previous_deadline;
    return true;
}
int64_t vault_runtime_retry_wait_us(void) {
    if (s_auth_fault) return 900000000LL; /* fault is not a timed unlock */
    int64_t left = s_next_auth - esp_timer_get_time();
    return left > 0 ? left : 0;
}
