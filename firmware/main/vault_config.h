#ifndef VAULT_CONFIG_H
#define VAULT_CONFIG_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define VAULT_DEFAULT_SSID      "MyEarPods"
/* The shared factory password of firmware up to 1.1.0. It is never used now: every
 * device gets its own random password on first boot (or when it still has
 * this one), shown on the LCD. Saving it as a new password is refused. */
#define VAULT_DEFAULT_PASS      "53cur3ty"
/* Random Wi-Fi password: 16 characters from 31 easy-to-read symbols (no
 * 0/o/1/l/i), in four hyphenated groups. About 79 bits. */
#define VAULT_WIFI_PASS_GROUPS  4
#define VAULT_WIFI_PASS_GROUP   4
#define VAULT_DEFAULT_CHANNEL   1

typedef enum {
    VAULT_LED_MODE_NORMAL = 0,
    VAULT_LED_MODE_DIM,
    VAULT_LED_MODE_STEALTH   // Completely dark
} vault_led_mode_t;

typedef struct {
    char wifi_ssid[33];
    char wifi_pass[65];
    uint8_t wifi_channel;
    bool wifi_hidden;
    uint32_t auto_lock_sec;     // 0 = disabled, e.g. 300 = 5 min
    bool usb_enabled;           // USB CDC-ACM communication enabled
    vault_led_mode_t led_mode;  // Status LED mode
    uint8_t lcd_brightness;     // 10-100%
    uint16_t lcd_rotation;      // 0, 90, 180, 270
    /* Added after 1.1.0; must stay last. Blobs saved by older firmware end
     * before this field and load with it false. */
    bool usb_read_only;         // Default for "Enable SD card drive": write-blocked
    /* Added after 1.1.0 with ble_enabled; keep appending new fields last. */
    bool ble_enabled;           // Bluetooth unlock for the Android app (off by default)
    bool lcd_hide_wifi;         // Do not show the Wi-Fi password/QR code on the screen
} vault_config_t;
/* Size of the settings blob saved by firmware before usb_read_only existed. */
#define VAULT_CONFIG_LEGACY_SIZE offsetof(vault_config_t, usb_read_only)
/* Size of the blob saved by development builds between 1.1.0 and this one
 * (usb_read_only, no ble_enabled). Missing trailing
 * fields load as false: Bluetooth off, Wi-Fi password shown. */
#define VAULT_CONFIG_PRE_BLE_SIZE offsetof(vault_config_t, ble_enabled)

/* Writes a new random Wi-Fi password (VAULT_WIFI_PASS_GROUPS groups). */
void vault_config_random_wifi_pass(char out[65]);

/**
 * Initialize configuration system and load settings from NVS.
 * Applies defaults if first run.
 */
esp_err_t vault_config_init(void);

/**
 * Get current system configuration.
 */
void vault_config_get(vault_config_t *out_cfg);

/**
 * Save new configuration to NVS.
 */
esp_err_t vault_config_validate(const vault_config_t *cfg);

esp_err_t vault_config_save(const vault_config_t *new_cfg);

/**
 * Reset all configuration settings back to factory defaults.
 */
esp_err_t vault_config_reset_defaults(void);

#ifdef __cplusplus
}
#endif

#endif // VAULT_CONFIG_H
