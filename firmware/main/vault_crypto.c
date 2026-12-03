#include "vault_crypto.h"
#include <stdlib.h>
#include <string.h>
#include "esp_random.h"
#include "esp_log.h"
#include "mbedtls/gcm.h"
#include "mbedtls/sha256.h"

#if defined(ESP_PLATFORM) && !defined(VAULT_KDF_HW_SHA)
#include "sdkconfig.h"
#include "soc/soc_caps.h"
/* Drive the SHA engine directly for PBKDF2 iterations where the engine can
 * save and restore a digest state (ESP32-S2/S3/C3 and later; not the original
 * ESP32's parallel engine). */
#if defined(CONFIG_MBEDTLS_HARDWARE_SHA) && defined(SOC_SHA_SUPPORT_RESUME) && \
    !defined(SOC_SHA_SUPPORT_PARALLEL_ENG)
#define VAULT_KDF_HW_SHA 1
#endif
#endif
#ifndef VAULT_KDF_HW_SHA
#define VAULT_KDF_HW_SHA 0
#endif
#if VAULT_KDF_HW_SHA
#include "sha/sha_core.h"
#endif

static const char *TAG = "vault_crypto";

void vault_secure_zero(void *v, size_t n) {
    if (!v || n == 0) return;
    volatile uint8_t *p = (volatile uint8_t *)v;
    while (n--) {
        *p++ = 0;
    }
}

esp_err_t vault_crypto_random(uint8_t *dest, size_t length) {
    if (!dest) return ESP_ERR_INVALID_ARG;
    esp_fill_random(dest, length);
    return ESP_OK;
}

#if VAULT_KDF_HW_SHA
/* Iterations to run per hold of the shared SHA/AES engine lock. A hold lasts
 * well under a millisecond, so other users of the engine are not starved. */
#ifndef VAULT_KDF_HW_CHUNK
#define VAULT_KDF_HW_CHUNK 128
#endif

typedef union {
    uint32_t words[16];
    uint8_t bytes[64];
} kdf_block_t;

/* Fixed SHA-256 padding for a 64-byte key pad followed by a 32-byte message:
 * the 32-byte digest, 0x80, zeros, and the 768-bit length (0x0300). */
static void kdf_pad_digest_block(kdf_block_t *b) {
    memset(&b->bytes[32], 0, 32);
    b->bytes[32] = 0x80;
    b->bytes[62] = 0x03;
}

/* Runs PBKDF2 iterations 2..iterations with the SHA engine held, the way
 * ESP-IDF's own fast WPA2 PSK derivation does: the ipad/opad midstates are
 * computed once and written back before each one-block hash, so each
 * iteration costs two engine blocks and no lock, clock or mbedTLS overhead.
 * u holds U1 on entry; t accumulates the XOR of every Ui. */
static void kdf_iterate_hw(const uint8_t key[64], uint8_t u[32], uint8_t t[32],
                           uint32_t iterations) {
    kdf_block_t pad, in, out;
    uint32_t ipad_state[8], opad_state[8];

    esp_sha_acquire_hardware();
    esp_sha_set_mode(SHA2_256);
    for (size_t i = 0; i < sizeof(pad.bytes); i++) pad.bytes[i] = key[i] ^ 0x36;
    esp_sha_block(SHA2_256, pad.words, true);
    esp_sha_read_digest_state(SHA2_256, ipad_state);
    for (size_t i = 0; i < sizeof(pad.bytes); i++) pad.bytes[i] = key[i] ^ 0x5c;
    esp_sha_block(SHA2_256, pad.words, true);
    esp_sha_read_digest_state(SHA2_256, opad_state);

    memcpy(in.bytes, u, 32);
    kdf_pad_digest_block(&in);
    kdf_pad_digest_block(&out);
    uint32_t held = 0;
    for (uint32_t c = 1; c < iterations; c++) {
        if (held == VAULT_KDF_HW_CHUNK) {
            esp_sha_release_hardware();
            esp_sha_acquire_hardware();
            esp_sha_set_mode(SHA2_256);
            held = 0;
        }
        /* inner = SHA256(ipad || U); the digest overwrites only bytes 0..31 */
        esp_sha_write_digest_state(SHA2_256, ipad_state);
        esp_sha_block(SHA2_256, in.words, false);
        esp_sha_read_digest_state(SHA2_256, out.words);
        /* U = SHA256(opad || inner) */
        esp_sha_write_digest_state(SHA2_256, opad_state);
        esp_sha_block(SHA2_256, out.words, false);
        esp_sha_read_digest_state(SHA2_256, in.words);
        for (size_t i = 0; i < 32; i++) t[i] ^= in.bytes[i];
        held++;
    }
    esp_sha_release_hardware();
    memcpy(u, in.bytes, 32);

    vault_secure_zero(&pad, sizeof(pad));
    vault_secure_zero(&in, sizeof(in));
    vault_secure_zero(&out, sizeof(out));
    vault_secure_zero(ipad_state, sizeof(ipad_state));
    vault_secure_zero(opad_state, sizeof(opad_state));
}

/* -1 untested, 0 failed self-test (portable path only), 1 verified. */
static int s_kdf_hw_state = -1;
#endif

/* PBKDF2-HMAC-SHA256 producing one 32-byte block (RFC 8018). The HMAC inner
 * and outer pad states are hashed once and cloned for every iteration, so each
 * iteration costs two SHA-256 compressions instead of the four a generic HMAC
 * reset/finish performs. With use_hw, iterations after the first run on the
 * SHA engine directly (kdf_iterate_hw). The output is identical to standard
 * PBKDF2 either way. */
static esp_err_t kdf_impl(const char *pin, size_t pin_len,
                          const uint8_t *salt, size_t salt_len,
                          uint32_t iterations, bool use_hw,
                          uint8_t *out_key) {
    static const uint8_t block_index[4] = {0, 0, 0, 1};
    uint8_t key[64] = {0}, pad[64], u[32], t[32];
    mbedtls_sha256_context inner, outer, work;
    mbedtls_sha256_init(&inner);
    mbedtls_sha256_init(&outer);
    mbedtls_sha256_init(&work);

    int ret = 0;
    if (pin_len > sizeof(key)) ret = mbedtls_sha256((const unsigned char *)pin, pin_len, key, 0);
    else memcpy(key, pin, pin_len);

    for (size_t i = 0; i < sizeof(pad); i++) pad[i] = key[i] ^ 0x36;
    if (!ret) ret = mbedtls_sha256_starts(&inner, 0);
    if (!ret) ret = mbedtls_sha256_update(&inner, pad, sizeof(pad));
    for (size_t i = 0; i < sizeof(pad); i++) pad[i] = key[i] ^ 0x5c;
    if (!ret) ret = mbedtls_sha256_starts(&outer, 0);
    if (!ret) ret = mbedtls_sha256_update(&outer, pad, sizeof(pad));

    /* U1 = HMAC(P, S || INT(1)) */
    if (!ret) {
        mbedtls_sha256_clone(&work, &inner);
        ret = mbedtls_sha256_update(&work, salt, salt_len);
    }
    if (!ret) ret = mbedtls_sha256_update(&work, block_index, sizeof(block_index));
    if (!ret) ret = mbedtls_sha256_finish(&work, u);
    if (!ret) {
        mbedtls_sha256_clone(&work, &outer);
        ret = mbedtls_sha256_update(&work, u, sizeof(u));
    }
    if (!ret) ret = mbedtls_sha256_finish(&work, u);
    memcpy(t, u, sizeof(t));

#if VAULT_KDF_HW_SHA
    if (!ret && use_hw && iterations > 1) {
        kdf_iterate_hw(key, u, t, iterations);
        iterations = 1;
    }
#else
    (void)use_hw;
#endif

    /* Ui = HMAC(P, Ui-1); T = U1 ^ ... ^ Uc */
    for (uint32_t c = 1; !ret && c < iterations; c++) {
        mbedtls_sha256_clone(&work, &inner);
        ret = mbedtls_sha256_update(&work, u, sizeof(u));
        if (!ret) ret = mbedtls_sha256_finish(&work, u);
        if (!ret) {
            mbedtls_sha256_clone(&work, &outer);
            ret = mbedtls_sha256_update(&work, u, sizeof(u));
        }
        if (!ret) ret = mbedtls_sha256_finish(&work, u);
        for (size_t i = 0; i < sizeof(t); i++) t[i] ^= u[i];
    }

    if (!ret) memcpy(out_key, t, VAULT_KEY_SIZE);
    mbedtls_sha256_free(&inner);
    mbedtls_sha256_free(&outer);
    mbedtls_sha256_free(&work);
    vault_secure_zero(&inner, sizeof(inner));
    vault_secure_zero(&outer, sizeof(outer));
    vault_secure_zero(&work, sizeof(work));
    vault_secure_zero(key, sizeof(key));
    vault_secure_zero(pad, sizeof(pad));
    vault_secure_zero(u, sizeof(u));
    vault_secure_zero(t, sizeof(t));
    if (ret != 0) {
        ESP_LOGE(TAG, "PBKDF2 derivation failed: -0x%04x", -ret);
        return ESP_FAIL;
    }
    return ESP_OK;
}

#if VAULT_KDF_HW_SHA
/* Before the engine path derives a real key, check it once against the
 * portable path on fixed inputs (short and >64-byte keys, enough iterations to
 * cross a lock hand-off). Any mismatch keeps every later unlock on the
 * portable path, so an engine problem can only cost speed, never a wrong key. */
static bool kdf_hw_verified(void) {
    if (s_kdf_hw_state >= 0) return s_kdf_hw_state == 1;
    static const uint8_t salt[32] = "vault-kdf-engine-self-test-salt";
    char long_pin[80];
    memset(long_pin, 'k', sizeof(long_pin));
    const struct { const char *pin; size_t len; } cases[] = {
        {"123456", 6},
        {long_pin, sizeof(long_pin)},
    };
    uint32_t rounds = VAULT_KDF_HW_CHUNK + 3;
    bool ok = true;
    for (size_t i = 0; ok && i < sizeof(cases) / sizeof(cases[0]); i++) {
        uint8_t hw[VAULT_KEY_SIZE], sw[VAULT_KEY_SIZE];
        ok = kdf_impl(cases[i].pin, cases[i].len, salt, sizeof(salt), rounds, true, hw) == ESP_OK &&
             kdf_impl(cases[i].pin, cases[i].len, salt, sizeof(salt), rounds, false, sw) == ESP_OK &&
             memcmp(hw, sw, sizeof(hw)) == 0;
        vault_secure_zero(hw, sizeof(hw));
        vault_secure_zero(sw, sizeof(sw));
    }
    s_kdf_hw_state = ok ? 1 : 0;
    if (!ok) ESP_LOGW(TAG, "SHA engine PBKDF2 self-test failed; using the portable path");
    return ok;
}
#endif

esp_err_t vault_crypto_kdf(const char *pin, size_t pin_len,
                           const uint8_t *salt, size_t salt_len,
                           uint32_t iterations,
                           uint8_t *out_key) {
    if (!pin || pin_len == 0 || !salt || salt_len == 0 || !out_key || iterations == 0) {
        return ESP_ERR_INVALID_ARG;
    }
#if VAULT_KDF_HW_SHA
    bool use_hw = kdf_hw_verified();
#else
    bool use_hw = false;
#endif
    return kdf_impl(pin, pin_len, salt, salt_len, iterations, use_hw, out_key);
}

static esp_err_t gcm_encrypt(mbedtls_gcm_context *gcm,
                             const uint8_t *iv, size_t iv_len,
                             const uint8_t *aad, size_t aad_len,
                             const uint8_t *input, size_t length,
                             uint8_t *output, uint8_t *tag, size_t tag_len) {
    /* ESP-IDF's accelerated GCM update requires non-null buffers even for an
     * empty message. Keep length zero so only the AAD and tag are processed. */
    uint8_t empty = 0;
    if (length == 0) input = output = &empty;
    int ret = mbedtls_gcm_crypt_and_tag(gcm, MBEDTLS_GCM_ENCRYPT, length, iv, iv_len,
                                        aad, aad_len, input, output, tag_len, tag);
    if (ret != 0) {
        ESP_LOGE(TAG, "mbedtls_gcm_crypt_and_tag failed: -0x%04x", -ret);
        return ESP_FAIL;
    }
    return ESP_OK;
}

static esp_err_t gcm_decrypt(mbedtls_gcm_context *gcm,
                             const uint8_t *iv, size_t iv_len,
                             const uint8_t *aad, size_t aad_len,
                             const uint8_t *input, size_t length,
                             const uint8_t *tag, size_t tag_len, uint8_t *output) {
    uint8_t empty = 0;
    if (length == 0) input = output = &empty;
    int ret = mbedtls_gcm_auth_decrypt(gcm, length, iv, iv_len, aad, aad_len,
                                       tag, tag_len, input, output);
    if (ret == MBEDTLS_ERR_GCM_AUTH_FAILED) {
        return ESP_ERR_INVALID_STATE; // Tag mismatch (corrupted data or wrong key)
    } else if (ret != 0) {
        ESP_LOGE(TAG, "mbedtls_gcm_auth_decrypt failed: -0x%04x", -ret);
        return ESP_FAIL;
    }
    return ESP_OK;
}

static bool gcm_setkey(mbedtls_gcm_context *gcm, const uint8_t *key) {
    mbedtls_gcm_init(gcm);
    int ret = mbedtls_gcm_setkey(gcm, MBEDTLS_CIPHER_ID_AES, key, 256);
    if (ret != 0) {
        ESP_LOGE(TAG, "mbedtls_gcm_setkey failed: -0x%04x", -ret);
        mbedtls_gcm_free(gcm);
        return false;
    }
    return true;
}

esp_err_t vault_crypto_aes_gcm_encrypt(const uint8_t *key,
                                       const uint8_t *iv, size_t iv_len,
                                       const uint8_t *aad, size_t aad_len,
                                       const uint8_t *input, size_t length,
                                       uint8_t *output,
                                       uint8_t *tag, size_t tag_len) {
    if (!key || !iv || !tag || (length > 0 && (!input || !output))) {
        return ESP_ERR_INVALID_ARG;
    }
    mbedtls_gcm_context gcm;
    if (!gcm_setkey(&gcm, key)) return ESP_FAIL;
    esp_err_t err = gcm_encrypt(&gcm, iv, iv_len, aad, aad_len, input, length, output, tag, tag_len);
    mbedtls_gcm_free(&gcm);
    return err;
}

esp_err_t vault_crypto_aes_gcm_decrypt(const uint8_t *key,
                                       const uint8_t *iv, size_t iv_len,
                                       const uint8_t *aad, size_t aad_len,
                                       const uint8_t *input, size_t length,
                                       const uint8_t *tag, size_t tag_len,
                                       uint8_t *output) {
    if (!key || !iv || !tag || (length > 0 && (!input || !output))) {
        return ESP_ERR_INVALID_ARG;
    }
    mbedtls_gcm_context gcm;
    if (!gcm_setkey(&gcm, key)) return ESP_FAIL;
    esp_err_t err = gcm_decrypt(&gcm, iv, iv_len, aad, aad_len, input, length, tag, tag_len, output);
    mbedtls_gcm_free(&gcm);
    return err;
}

struct vault_gcm {
    mbedtls_gcm_context gcm;
};

vault_gcm_t *vault_gcm_create(const uint8_t key[VAULT_KEY_SIZE]) {
    if (!key) return NULL;
    vault_gcm_t *ctx = calloc(1, sizeof(*ctx));
    if (!ctx) return NULL;
    if (!gcm_setkey(&ctx->gcm, key)) {
        vault_secure_zero(ctx, sizeof(*ctx));
        free(ctx);
        return NULL;
    }
    return ctx;
}

void vault_gcm_destroy(vault_gcm_t *ctx) {
    if (!ctx) return;
    mbedtls_gcm_free(&ctx->gcm);
    vault_secure_zero(ctx, sizeof(*ctx));
    free(ctx);
}

esp_err_t vault_gcm_encrypt(vault_gcm_t *ctx,
                            const uint8_t *iv, size_t iv_len,
                            const uint8_t *aad, size_t aad_len,
                            const uint8_t *input, size_t length,
                            uint8_t *output, uint8_t *tag, size_t tag_len) {
    if (!ctx || !iv || !tag || (length > 0 && (!input || !output))) return ESP_ERR_INVALID_ARG;
    return gcm_encrypt(&ctx->gcm, iv, iv_len, aad, aad_len, input, length, output, tag, tag_len);
}

esp_err_t vault_gcm_decrypt(vault_gcm_t *ctx,
                            const uint8_t *iv, size_t iv_len,
                            const uint8_t *aad, size_t aad_len,
                            const uint8_t *input, size_t length,
                            const uint8_t *tag, size_t tag_len, uint8_t *output) {
    if (!ctx || !iv || !tag || (length > 0 && (!input || !output))) return ESP_ERR_INVALID_ARG;
    return gcm_decrypt(&ctx->gcm, iv, iv_len, aad, aad_len, input, length, tag, tag_len, output);
}
