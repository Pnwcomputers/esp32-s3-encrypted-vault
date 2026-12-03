#ifndef VAULT_RECOVERY_H
#define VAULT_RECOVERY_H

/*
 * Recovery key: an independent wrapping of the vault data key (DEK).
 *
 * The recovery key is a random 128-bit secret shown to the user once as a
 * 30-character code in six groups of five (Crockford base32, 22-bit typo
 * check). PBKDF2-HMAC-SHA256 of the secret bytes with a separate random salt
 * derives a key that AES-256-GCM wraps the DEK in /vault/recovery.key.
 * vault.meta (the PIN wrapping) is never touched here, so changing the PIN
 * keeps the recovery key valid and cards without a recovery key are unchanged.
 * See docs/RECOVERY_KEY.md for the exact format and test vectors.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include "esp_err.h"
#include "vault_crypto.h"
#include "vault_storage.h"

#ifdef __cplusplus
extern "C" {
#endif

#define VAULT_RECOVERY_PATH        VAULT_DIR "/recovery.key"
#define VAULT_RECOVERY_MAGIC       0x564C5452u /* "VLTR" little-endian */
#define VAULT_RECOVERY_VERSION     1
#define VAULT_RECOVERY_SECRET_SIZE 16
#define VAULT_RECOVERY_KEY_ID_SIZE 4
#define VAULT_RECOVERY_SYMBOLS     30
/* "XXXXX-XXXXX-XXXXX-XXXXX-XXXXX-XXXXX" plus NUL. */
#define VAULT_RECOVERY_CODE_BUF    36
/* "XXXX-XXXX" plus NUL. */
#define VAULT_RECOVERY_ID_BUF      10

#pragma pack(push, 1)
typedef struct {
    uint32_t magic;                               /* VLTR */
    uint8_t version;                              /* 1 */
    uint8_t reserved[3];                          /* zero */
    uint32_t iterations;                          /* PBKDF2 rounds */
    uint8_t key_id[VAULT_RECOVERY_KEY_ID_SIZE];   /* random, shown to match paper copies */
    uint8_t salt[VAULT_SALT_SIZE];
    /* Everything above is authenticated as GCM AAD. */
    uint8_t iv[VAULT_IV_SIZE];
    uint8_t wrapped_dek[VAULT_KEY_SIZE];
    uint8_t tag[VAULT_TAG_SIZE];
} vault_recovery_record_t;
#pragma pack(pop)

#define VAULT_RECOVERY_AAD_SIZE offsetof(vault_recovery_record_t, iv)

typedef struct {
    bool present;
    char key_id[VAULT_RECOVERY_ID_BUF];
} vault_recovery_info_t;

/* Format a secret as the user-facing code. Pure; no I/O. */
esp_err_t vault_recovery_encode(const uint8_t secret[VAULT_RECOVERY_SECRET_SIZE],
                                char out[VAULT_RECOVERY_CODE_BUF]);

/* Parse a typed code. Ignores case, dashes and spaces; reads O as 0 and I/L as 1.
 * ESP_ERR_INVALID_ARG: wrong length or characters. ESP_ERR_INVALID_CRC: typo check
 * failed (the code was mistyped, not a wrong key). */
esp_err_t vault_recovery_decode(const char *text, uint8_t secret[VAULT_RECOVERY_SECRET_SIZE]);

/* Generate a new recovery key wrapping dek and atomically replace recovery.key.
 * The previous recovery key stops working once this returns ESP_OK.
 * code_out receives the only copy of the code; callers must erase it. */
esp_err_t vault_recovery_create(const uint8_t dek[VAULT_KEY_SIZE],
                                char code_out[VAULT_RECOVERY_CODE_BUF],
                                char key_id_out[VAULT_RECOVERY_ID_BUF]);

/* Unwrap the DEK with a typed code.
 * ESP_ERR_INVALID_ARG / ESP_ERR_INVALID_CRC: malformed or mistyped code (no
 * file read; callers should not count it as a guess). ESP_ERR_NOT_FOUND: no
 * recovery key on this card. ESP_ERR_INVALID_STATE: well-formed code that is
 * not this card's key. ESP_FAIL: unreadable or unsupported record. */
esp_err_t vault_recovery_unwrap(const char *code, uint8_t dek_out[VAULT_KEY_SIZE]);

/* Delete recovery.key (and any leftover temporary/backup copy). */
esp_err_t vault_recovery_remove(void);

/* Whether a recovery key exists and its displayable key ID. */
esp_err_t vault_recovery_info(vault_recovery_info_t *out);

#ifdef __cplusplus
}
#endif

#endif /* VAULT_RECOVERY_H */
