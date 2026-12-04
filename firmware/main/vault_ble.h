#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

esp_err_t vault_ble_start(void);
/* Advertise only while true (call with "vault is locked"). Idempotent; a
 * connected phone stays connected. */
void vault_ble_set_discoverable(bool discoverable);
/* Returns -1 when there is no pairing prompt. */
int32_t vault_ble_passkey(void);
