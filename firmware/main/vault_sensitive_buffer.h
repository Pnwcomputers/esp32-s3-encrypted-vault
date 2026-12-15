#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "vault_crypto.h"

/* Caller owns the buffer and guarantees capacity >= *used. Keep the
 * unconsumed prefix contiguous and erase the vacated bytes. */
static inline bool vault_discard_sensitive_prefix(uint8_t *buffer, size_t *used,
                                                   size_t discard) {
    if (!buffer || !used || discard > *used) return false;
    if (!discard) return true;
    size_t remaining = *used - discard;
    memmove(buffer, buffer + discard, remaining);
    vault_secure_zero(buffer + remaining, discard);
    *used = remaining;
    return true;
}
