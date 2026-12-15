/* Isolated OTA experiment; no vault, SD mount, radio, USB CDC/MSC or secrets. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "sdkconfig.h"
#include "esp_app_desc.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#if defined(CONFIG_SECURE_BOOT) || defined(CONFIG_SECURE_FLASH_ENC_ENABLED) || defined(CONFIG_BOOTLOADER_APP_ANTI_ROLLBACK)
#error "This reversible lab must not enable irreversible security features"
#endif
#if !defined(CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE) || !defined(CONFIG_SECURE_SIGNED_ON_UPDATE_NO_SECURE_BOOT) || !defined(CONFIG_SECURE_SIGNED_APPS_RSA_SCHEME)
#error "Signed RSA updates and rollback are required"
#endif

static const char *TAG = "ota_lab";
static bool is_ota(const esp_partition_t *p) {
    return p && p->type == ESP_PARTITION_TYPE_APP &&
        (p->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_0 ||
         p->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_1);
}

#if LAB_RUNNER
extern const uint8_t candidate_start[] asm("_binary_candidate_bin_start");
extern const uint8_t candidate_end[] asm("_binary_candidate_bin_end");
extern const uint8_t other_start[] asm("_binary_other_board_bin_start");
extern const uint8_t other_end[] asm("_binary_other_board_bin_end");

static esp_err_t stage(const esp_partition_t *running, const uint8_t *image,
                       size_t size, bool tamper) {
    esp_ota_img_states_t state;
    if (esp_ota_get_state_partition(running, &state) != ESP_OK ||
        state != ESP_OTA_IMG_VALID) return ESP_ERR_INVALID_STATE;
    const esp_partition_t *dest = esp_ota_get_next_update_partition(running);
    if (!is_ota(dest) || dest->address == running->address)
        return ESP_ERR_INVALID_STATE;
    if (!image || size < 4096 || size > dest->size) return ESP_ERR_INVALID_SIZE;
    esp_ota_handle_t handle;
    esp_err_t err = esp_ota_begin(dest, size, &handle);
    if (err != ESP_OK) return err;
    /* Chunks are copied from embedded read-only fixtures; never accept arbitrary
     * serial bytes or expose raw flash access. Tamper a byte in the signature
     * sector (the last 4 KiB) for a deliberate negative trial. */
    uint8_t block[1024];
    for (size_t pos = 0; pos < size;) {
        size_t n = size - pos;
        if (n > sizeof(block)) n = sizeof(block);
        memcpy(block, image + pos, n);
        size_t flip = size - 4096 + 32;
        if (tamper && flip >= pos && flip - pos < n) block[flip - pos] ^= 1;
        err = esp_ota_write(handle, block, n);
        if (err != ESP_OK) {
            (void)esp_ota_abort(handle);
            return err;
        }
        pos += n;
    }
    /* End consumes the handle on success AND error. It verifies the image
     * and signature with the running app's key digest in this SDK mode. */
    err = esp_ota_end(handle);
    if (err != ESP_OK) return err;
    if (tamper) {
        ESP_LOGE(TAG, "UNEXPECTED: corrupted image passed SDK validation");
        return ESP_FAIL;
    }
    esp_app_desc_t desc;
    err = esp_ota_get_partition_description(dest, &desc);
    if (err != ESP_OK) return err;
    /* Only inspect the descriptor as trusted metadata after image verification.
     * Board identifiers are lab build names, not hardware attestation. */
    if (strncmp(desc.project_name, LAB_PROJECT_NAME, sizeof(desc.project_name)) ||
        strncmp(desc.version, "lab-candidate", sizeof(desc.version)))
        return ESP_ERR_INVALID_ARG;
    err = esp_ota_set_boot_partition(dest);
    if (err == ESP_OK) ESP_LOGI(TAG, "Selected %s; restart with n", dest->label);
    return err;
}
#endif

void app_main(void) {
    const esp_partition_t *running = esp_ota_get_running_partition();
    if (!is_ota(running) || esp_ota_get_app_partition_count() != 2) {
        ESP_LOGE(TAG, "Expected two OTA slots; no update permitted");
        return;
    }
    esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
    esp_err_t state_err = esp_ota_get_state_partition(running, &state);
    ESP_LOGI(TAG, "ISOLATED LAB %s %s running=%s state=%d status=%s",
             LAB_PROJECT_NAME, LAB_RUNNER ? "runner" : "candidate",
             running->label, (int)state, esp_err_to_name(state_err));
    if (state_err != ESP_OK && state_err != ESP_ERR_NOT_FOUND) return;
    /* A freshly flashed OTA0 may have no valid OTA metadata. Register it as
     * the first trial, reboot, then explicitly accept it before any update.
     * No automatic acceptance; a reset during a pending trial may roll back. */
    if (LAB_RUNNER && running->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_0 &&
        (state_err == ESP_ERR_NOT_FOUND || state == ESP_OTA_IMG_UNDEFINED))
        puts("i: initialize baseline OTA metadata and reboot");
    puts("a: accept pending trial; r: reject pending trial; n: restart");
#if LAB_RUNNER
    puts("u: stage signed candidate; t: tampered signature test; w: signed wrong-board test");
#endif
    while (1) {
        int ch = getchar();
        if (ch == EOF) {
            clearerr(stdin);
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }
        esp_err_t err = ESP_ERR_INVALID_STATE;
        if (ch == '\n' || ch == '\r') continue;
        if (ch == 'n') esp_restart();
        if (ch == 'i' && LAB_RUNNER && running->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_0 &&
            (state_err == ESP_ERR_NOT_FOUND || state == ESP_OTA_IMG_UNDEFINED)) {
            err = esp_ota_set_boot_partition(running);
            if (err == ESP_OK) esp_restart();
        }
        if (ch == 'a' && state_err == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY) {
            err = esp_ota_mark_app_valid_cancel_rollback();
            state_err = esp_ota_get_state_partition(running, &state);
        }
        if (ch == 'r' && state_err == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY) {
            if (esp_ota_check_rollback_is_possible())
                err = esp_ota_mark_app_invalid_rollback_and_reboot();
        }
#if LAB_RUNNER
        /* Once a candidate has been selected, do not erase it with another
         * staging request before the next reboot. */
        const esp_partition_t *boot = esp_ota_get_boot_partition();
        if ((ch == 'u' || ch == 't' || ch == 'w') && boot && boot->address == running->address) {
            const uint8_t *start = ch == 'w' ? other_start : candidate_start;
            const uint8_t *end = ch == 'w' ? other_end : candidate_end;
            err = stage(running, start, (size_t)(end - start), ch == 't');
        }
#endif
        ESP_LOGI(TAG, "command %c result=%s", ch, esp_err_to_name(err));
    }
}
