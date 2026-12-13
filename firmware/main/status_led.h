#pragma once

#include <stdbool.h>
#include "esp_err.h"
#include "vault_config.h"

typedef enum {
    VAULT_LED_LOCKED = 0,
    VAULT_LED_PIN_ENTRY,
    VAULT_LED_AUTH_SUCCESS,
    VAULT_LED_AUTH_FAILURE,
    VAULT_LED_UNLOCKED,
    VAULT_LED_TRANSFER,
    VAULT_LED_TRANSFER_COMPLETE,
    VAULT_LED_RECOVERY_ERROR,
} vault_led_state_t;

/* Initializes the onboard RGB LED (WS2812 or APA102, per board) and starts its non-blocking pattern task.
 * A failure is reported to the log but does not prevent the vault UI from starting.
 */
esp_err_t vault_status_led_init(void);

/* Safe to call from ordinary tasks and HTTP handlers. Never waits for a pattern. */
void vault_status_led_set_state(vault_led_state_t state);

/* Explicitly clear a latched recovery/security fault after it has been handled. */
void vault_status_led_clear_recovery_fault(vault_led_state_t next_state);

void vault_status_led_set_mode(vault_led_mode_t mode);

/* What the USB drive is doing while the vault is unlocked. It changes the
 * unlocked color; it never overrides a recovery fault. */
typedef enum {
    VAULT_LED_DRIVE_NONE = 0,   /* not connected to the computer */
    VAULT_LED_DRIVE_CREATING,   /* new encrypted drive being prepared */
    VAULT_LED_DRIVE_READY,      /* mounted read/write */
    VAULT_LED_DRIVE_READ_ONLY,  /* mounted write-blocked */
} vault_led_drive_t;
void vault_status_led_set_drive(vault_led_drive_t drive);

/* Bluetooth pairing in progress (a passkey is on the screen). */
void vault_status_led_set_pairing(bool pairing);

/* One USB drive read or write happened: the LED flickers briefly, like a
 * disk activity light. Lock-free and safe from any task. */
void vault_status_led_activity(bool write);
