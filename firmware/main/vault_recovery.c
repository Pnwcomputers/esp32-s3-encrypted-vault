#include "vault_recovery.h"
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/stat.h>
#include "mbedtls/sha256.h"
#include "esp_log.h"

static const char *TAG = "vault_recovery";

static const char ALPHABET[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ"; /* Crockford base32 */
static const char CHECK_LABEL[] = "PNWC-VAULT-RECOVERY-v1";
#define CHECK_BITS 22 /* 30 symbols * 5 bits = 150 = 128 secret + 22 check */

/* First 22 bits of SHA-256(label || secret), left-aligned in a 24-bit value. */
static esp_err_t check_bits(const uint8_t secret[VAULT_RECOVERY_SECRET_SIZE], uint32_t *out) {
    uint8_t buf[sizeof(CHECK_LABEL) - 1 + VAULT_RECOVERY_SECRET_SIZE];
    uint8_t digest[32];
    memcpy(buf, CHECK_LABEL, sizeof(CHECK_LABEL) - 1);
    memcpy(buf + sizeof(CHECK_LABEL) - 1, secret, VAULT_RECOVERY_SECRET_SIZE);
    int rc = mbedtls_sha256(buf, sizeof(buf), digest, 0);
    vault_secure_zero(buf, sizeof(buf));
    if (rc != 0) return ESP_FAIL;
    *out = ((uint32_t)digest[0] << 14) | ((uint32_t)digest[1] << 6) | (digest[2] >> 2);
    vault_secure_zero(digest, sizeof(digest));
    return ESP_OK;
}

/* Bit i (MSB-first) of secret || check. */
static unsigned payload_bit(const uint8_t *secret, uint32_t check, unsigned i) {
    if (i < 128) return (secret[i / 8] >> (7 - i % 8)) & 1u;
    return (check >> (CHECK_BITS - 1 - (i - 128))) & 1u;
}

esp_err_t vault_recovery_encode(const uint8_t secret[VAULT_RECOVERY_SECRET_SIZE],
                                char out[VAULT_RECOVERY_CODE_BUF]) {
    if (!secret || !out) return ESP_ERR_INVALID_ARG;
    uint32_t check;
    if (check_bits(secret, &check) != ESP_OK) return ESP_FAIL;
    size_t pos = 0;
    for (unsigned s = 0; s < VAULT_RECOVERY_SYMBOLS; s++) {
        unsigned v = 0;
        for (unsigned b = 0; b < 5; b++) v = (v << 1) | payload_bit(secret, check, s * 5 + b);
        if (s && s % 5 == 0) out[pos++] = '-';
        out[pos++] = ALPHABET[v];
    }
    out[pos] = '\0';
    check = 0;
    return ESP_OK;
}

static int symbol_value(char c) {
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    if (c == 'O') c = '0';
    if (c == 'I' || c == 'L') c = '1';
    const char *p = strchr(ALPHABET, c);
    return (c && p) ? (int)(p - ALPHABET) : -1;
}

esp_err_t vault_recovery_decode(const char *text, uint8_t secret[VAULT_RECOVERY_SECRET_SIZE]) {
    if (!text || !secret) return ESP_ERR_INVALID_ARG;
    uint8_t values[VAULT_RECOVERY_SYMBOLS];
    unsigned n = 0;
    esp_err_t err = ESP_OK;
    for (const char *p = text; *p; p++) {
        if (*p == '-' || *p == ' ') continue;
        int v = symbol_value(*p);
        if (v < 0 || n >= VAULT_RECOVERY_SYMBOLS) { err = ESP_ERR_INVALID_ARG; break; }
        values[n++] = (uint8_t)v;
    }
    if (err == ESP_OK && n != VAULT_RECOVERY_SYMBOLS) err = ESP_ERR_INVALID_ARG;
    uint32_t typed_check = 0, expected = 0;
    if (err == ESP_OK) {
        memset(secret, 0, VAULT_RECOVERY_SECRET_SIZE);
        for (unsigned i = 0; i < VAULT_RECOVERY_SYMBOLS * 5; i++) {
            unsigned bit = (values[i / 5] >> (4 - i % 5)) & 1u;
            if (i < 128) secret[i / 8] |= (uint8_t)(bit << (7 - i % 8));
            else typed_check = (typed_check << 1) | bit;
        }
        if (check_bits(secret, &expected) != ESP_OK) err = ESP_FAIL;
        else if (expected != typed_check) err = ESP_ERR_INVALID_CRC;
    }
    vault_secure_zero(values, sizeof(values));
    if (err != ESP_OK) vault_secure_zero(secret, VAULT_RECOVERY_SECRET_SIZE);
    return err;
}

static void format_key_id(const uint8_t id[VAULT_RECOVERY_KEY_ID_SIZE], char out[VAULT_RECOVERY_ID_BUF]) {
    snprintf(out, VAULT_RECOVERY_ID_BUF, "%02X%02X-%02X%02X", id[0], id[1], id[2], id[3]);
}

static esp_err_t derive_kek(const uint8_t secret[VAULT_RECOVERY_SECRET_SIZE],
                            const vault_recovery_record_t *rec, uint8_t kek[VAULT_KEY_SIZE]) {
    return vault_crypto_kdf((const char *)secret, VAULT_RECOVERY_SECRET_SIZE,
                            rec->salt, VAULT_SALT_SIZE, rec->iterations, kek);
}

/* A crash between the two renames leaves only the .bak copy; put it back. */
static void recover_backup(void) {
    struct stat st;
    if (stat(VAULT_RECOVERY_PATH, &st) != 0) rename(VAULT_RECOVERY_PATH ".bak", VAULT_RECOVERY_PATH);
}

static esp_err_t write_record(const vault_recovery_record_t *rec) {
    const char *tmp = VAULT_RECOVERY_PATH ".tmp";
    const char *bak = VAULT_RECOVERY_PATH ".bak";
    FILE *fp = fopen(tmp, "wb");
    if (!fp) return ESP_FAIL;
    bool ok = fwrite(rec, 1, sizeof(*rec), fp) == sizeof(*rec);
    if (fflush(fp) != 0) ok = false;
    if (fsync(fileno(fp)) != 0) ok = false;
    if (fclose(fp) != 0) ok = false;
    if (!ok) { unlink(tmp); return ESP_FAIL; }
    /* FAT rename cannot replace an existing file. */
    unlink(bak);
    if (rename(VAULT_RECOVERY_PATH, bak) != 0 && errno != ENOENT) { unlink(tmp); return ESP_FAIL; }
    if (rename(tmp, VAULT_RECOVERY_PATH) != 0) {
        rename(bak, VAULT_RECOVERY_PATH);
        unlink(tmp);
        return ESP_FAIL;
    }
    unlink(bak); /* The old wrapped copy must not outlive the replacement. */
    return ESP_OK;
}

static esp_err_t read_record(vault_recovery_record_t *rec) {
    recover_backup();
    FILE *fp = fopen(VAULT_RECOVERY_PATH, "rb");
    if (!fp) return errno == ENOENT ? ESP_ERR_NOT_FOUND : ESP_FAIL;
    size_t got = fread(rec, 1, sizeof(*rec), fp);
    fclose(fp);
    if (got != sizeof(*rec) || rec->magic != VAULT_RECOVERY_MAGIC ||
        rec->version != VAULT_RECOVERY_VERSION ||
        rec->iterations < 1000 || rec->iterations > 1000000) {
        ESP_LOGE(TAG, "recovery.key unreadable or unsupported");
        return ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t vault_recovery_create(const uint8_t dek[VAULT_KEY_SIZE],
                                char code_out[VAULT_RECOVERY_CODE_BUF],
                                char key_id_out[VAULT_RECOVERY_ID_BUF]) {
    if (!dek || !code_out) return ESP_ERR_INVALID_ARG;
    vault_recovery_record_t rec = {0};
    rec.magic = VAULT_RECOVERY_MAGIC;
    rec.version = VAULT_RECOVERY_VERSION;
    rec.iterations = VAULT_PBKDF2_ROUNDS;
    uint8_t secret[VAULT_RECOVERY_SECRET_SIZE];
    uint8_t kek[VAULT_KEY_SIZE];
    esp_err_t err = vault_crypto_random(secret, sizeof(secret));
    if (err == ESP_OK) err = vault_crypto_random(rec.key_id, sizeof(rec.key_id));
    if (err == ESP_OK) err = vault_crypto_random(rec.salt, sizeof(rec.salt));
    if (err == ESP_OK) err = vault_crypto_random(rec.iv, sizeof(rec.iv));
    if (err == ESP_OK) err = derive_kek(secret, &rec, kek);
    if (err == ESP_OK)
        err = vault_crypto_aes_gcm_encrypt(kek, rec.iv, VAULT_IV_SIZE,
                                           (const uint8_t *)&rec, VAULT_RECOVERY_AAD_SIZE,
                                           dek, VAULT_KEY_SIZE, rec.wrapped_dek,
                                           rec.tag, VAULT_TAG_SIZE);
    vault_secure_zero(kek, sizeof(kek));
    if (err == ESP_OK) err = vault_recovery_encode(secret, code_out);
    vault_secure_zero(secret, sizeof(secret));
    if (err == ESP_OK) err = write_record(&rec);
    if (err == ESP_OK && key_id_out) format_key_id(rec.key_id, key_id_out);
    if (err != ESP_OK) vault_secure_zero(code_out, VAULT_RECOVERY_CODE_BUF);
    vault_secure_zero(&rec, sizeof(rec));
    if (err == ESP_OK) ESP_LOGI(TAG, "Recovery key created");
    return err;
}

esp_err_t vault_recovery_unwrap(const char *code, uint8_t dek_out[VAULT_KEY_SIZE]) {
    if (!code || !dek_out) return ESP_ERR_INVALID_ARG;
    uint8_t secret[VAULT_RECOVERY_SECRET_SIZE];
    esp_err_t err = vault_recovery_decode(code, secret);
    if (err != ESP_OK) return err;
    vault_recovery_record_t rec;
    uint8_t kek[VAULT_KEY_SIZE];
    err = read_record(&rec);
    if (err == ESP_OK) err = derive_kek(secret, &rec, kek);
    vault_secure_zero(secret, sizeof(secret));
    if (err == ESP_OK)
        err = vault_crypto_aes_gcm_decrypt(kek, rec.iv, VAULT_IV_SIZE,
                                           (const uint8_t *)&rec, VAULT_RECOVERY_AAD_SIZE,
                                           rec.wrapped_dek, VAULT_KEY_SIZE,
                                           rec.tag, VAULT_TAG_SIZE, dek_out);
    vault_secure_zero(kek, sizeof(kek));
    vault_secure_zero(&rec, sizeof(rec));
    if (err != ESP_OK) vault_secure_zero(dek_out, VAULT_KEY_SIZE);
    return err;
}

esp_err_t vault_recovery_remove(void) {
    unlink(VAULT_RECOVERY_PATH ".tmp");
    unlink(VAULT_RECOVERY_PATH ".bak");
    if (unlink(VAULT_RECOVERY_PATH) != 0 && errno != ENOENT) return ESP_FAIL;
    ESP_LOGI(TAG, "Recovery key removed");
    return ESP_OK;
}

esp_err_t vault_recovery_info(vault_recovery_info_t *out) {
    if (!out) return ESP_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));
    vault_recovery_record_t rec;
    esp_err_t err = read_record(&rec);
    if (err == ESP_ERR_NOT_FOUND) return ESP_OK;
    if (err != ESP_OK) return err;
    out->present = true;
    format_key_id(rec.key_id, out->key_id);
    vault_secure_zero(&rec, sizeof(rec));
    return ESP_OK;
}
