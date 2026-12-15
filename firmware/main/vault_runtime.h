#pragma once
#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>
/* Serialize HTTP requests, USB commands and idle locking. Initialize before tasks. */
esp_err_t vault_runtime_init(void);
void vault_runtime_enter(void);
void vault_runtime_leave(void);
void vault_runtime_touch(void);
void vault_runtime_poll(void);
/* Shared PIN retry budget. Call under the runtime gate. */
bool vault_runtime_auth_allowed(void);
/* False means retry state could not be persisted; do not grant a new session. */
bool vault_runtime_auth_result(bool accepted);
bool vault_runtime_auth_fault(void);
/* Time left before the next attempt is allowed (0 when allowed). */
int64_t vault_runtime_retry_wait_us(void);
