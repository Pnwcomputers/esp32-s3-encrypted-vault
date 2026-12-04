#include "vault_pq.h"
#include <string.h>
#include "vault_crypto.h"
#include "mbedtls/sha256.h"

#define OKM_SIZE (VAULT_KEY_SIZE + VAULT_IV_SIZE)
#define AAD_SIZE (4 + VAULT_PQ_KEY_ID_SIZE)

_Static_assert(VAULT_PQ_REQUEST_SIZE == 1170, "VPQ1 request size is part of the wire format");
_Static_assert(VAULT_PQ_TAG_SIZE == VAULT_TAG_SIZE, "GCM tag size");

static int sha256(const uint8_t *data, size_t len, uint8_t out[32]) {
    return mbedtls_sha256(data, len, out, 0);
}

/* HMAC-SHA256 over up to two message parts (RFC 2104). */
static int hmac_sha256(const uint8_t *key, size_t key_len,
                       const uint8_t *a, size_t a_len,
                       const uint8_t *b, size_t b_len,
                       const uint8_t *c, size_t c_len,
                       uint8_t out[32]) {
    uint8_t k[64] = {0}, pad[64], inner[32];
    mbedtls_sha256_context ctx;
    mbedtls_sha256_init(&ctx);
    int ret = 0;
    if (key_len > sizeof(k)) ret = sha256(key, key_len, k);
    else if (key_len) memcpy(k, key, key_len);

    for (size_t i = 0; i < sizeof(pad); i++) pad[i] = k[i] ^ 0x36;
    if (!ret) ret = mbedtls_sha256_starts(&ctx, 0);
    if (!ret) ret = mbedtls_sha256_update(&ctx, pad, sizeof(pad));
    if (!ret && a_len) ret = mbedtls_sha256_update(&ctx, a, a_len);
    if (!ret && b_len) ret = mbedtls_sha256_update(&ctx, b, b_len);
    if (!ret && c_len) ret = mbedtls_sha256_update(&ctx, c, c_len);
    if (!ret) ret = mbedtls_sha256_finish(&ctx, inner);

    for (size_t i = 0; i < sizeof(pad); i++) pad[i] = k[i] ^ 0x5c;
    if (!ret) ret = mbedtls_sha256_starts(&ctx, 0);
    if (!ret) ret = mbedtls_sha256_update(&ctx, pad, sizeof(pad));
    if (!ret) ret = mbedtls_sha256_update(&ctx, inner, sizeof(inner));
    if (!ret) ret = mbedtls_sha256_finish(&ctx, out);

    mbedtls_sha256_free(&ctx);
    vault_secure_zero(&ctx, sizeof(ctx));
    vault_secure_zero(k, sizeof(k));
    vault_secure_zero(pad, sizeof(pad));
    vault_secure_zero(inner, sizeof(inner));
    if (ret) vault_secure_zero(out, 32);
    return ret;
}

esp_err_t vault_pq_hkdf_sha256(const uint8_t *salt, size_t salt_len,
                               const uint8_t *ikm, size_t ikm_len,
                               const uint8_t *info, size_t info_len,
                               uint8_t *okm, size_t okm_len) {
    static const uint8_t zero_salt[32] = {0};
    if ((!ikm && ikm_len) || (!info && info_len) || (!salt && salt_len) || !okm ||
        okm_len == 0 || okm_len > 255 * 32) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!salt || salt_len == 0) {
        salt = zero_salt;
        salt_len = sizeof(zero_salt);
    }
    uint8_t prk[32], t[32];
    int ret = hmac_sha256(salt, salt_len, ikm, ikm_len, NULL, 0, NULL, 0, prk);
    size_t done = 0, t_len = 0;
    for (uint8_t counter = 1; !ret && done < okm_len; counter++) {
        ret = hmac_sha256(prk, sizeof(prk), t, t_len, info, info_len, &counter, 1, t);
        t_len = sizeof(t);
        size_t n = okm_len - done < sizeof(t) ? okm_len - done : sizeof(t);
        if (!ret) memcpy(okm + done, t, n);
        done += n;
    }
    vault_secure_zero(prk, sizeof(prk));
    vault_secure_zero(t, sizeof(t));
    if (ret) {
        vault_secure_zero(okm, okm_len);
        return ESP_FAIL;
    }
    return ESP_OK;
}

static esp_err_t finish_offer(vault_pq_offer_t *offer, int ret) {
    if (!ret) ret = sha256(offer->ek, sizeof(offer->ek), offer->ek_hash);
    if (ret) {
        vault_pq_offer_wipe(offer);
        return ESP_FAIL;
    }
    memcpy(offer->key_id, offer->ek_hash, sizeof(offer->key_id));
    return ESP_OK;
}

esp_err_t vault_pq_offer_create(vault_pq_offer_t *offer) {
    if (!offer) return ESP_ERR_INVALID_ARG;
    return finish_offer(offer, vault_mlkem768_keypair(offer->ek, offer->dk));
}

esp_err_t vault_pq_offer_create_derand(vault_pq_offer_t *offer, const uint8_t coins[64]) {
    if (!offer || !coins) return ESP_ERR_INVALID_ARG;
    return finish_offer(offer, vault_mlkem768_keypair_derand(offer->ek, offer->dk, coins));
}

void vault_pq_offer_wipe(vault_pq_offer_t *offer) {
    if (offer) vault_secure_zero(offer, sizeof(*offer));
}

/* Key, nonce and AAD for one request, from the shared secret and ek. */
static esp_err_t derive(const uint8_t ek_hash[32], const uint8_t ss[VAULT_MLKEM768_SSBYTES],
                        uint8_t okm[OKM_SIZE], uint8_t aad[AAD_SIZE]) {
    memcpy(aad, VAULT_PQ_MAGIC, 4);
    memcpy(aad + 4, ek_hash, VAULT_PQ_KEY_ID_SIZE);
    return vault_pq_hkdf_sha256(ek_hash, 32, ss, VAULT_MLKEM768_SSBYTES,
                                (const uint8_t *)VAULT_PQ_INFO, sizeof(VAULT_PQ_INFO) - 1,
                                okm, OKM_SIZE);
}

esp_err_t vault_pq_open(const vault_pq_offer_t *offer,
                        const uint8_t *request, size_t request_len,
                        bool *read_only, char pin[VAULT_PQ_PIN_MAX + 1]) {
    if (!offer || !request || !read_only || !pin) return ESP_ERR_INVALID_ARG;
    if (request_len != VAULT_PQ_REQUEST_SIZE) return ESP_ERR_INVALID_SIZE;

    uint8_t ss[VAULT_MLKEM768_SSBYTES], okm[OKM_SIZE], aad[AAD_SIZE], plain[VAULT_PQ_PLAIN_SIZE];
    const uint8_t *sealed = request + VAULT_MLKEM768_CIPHERTEXTBYTES;
    esp_err_t err = vault_mlkem768_dec(ss, request, offer->dk) ? ESP_FAIL : ESP_OK;
    if (err == ESP_OK) err = derive(offer->ek_hash, ss, okm, aad);
    if (err == ESP_OK) {
        err = vault_crypto_aes_gcm_decrypt(okm, okm + VAULT_KEY_SIZE, VAULT_IV_SIZE,
                                           aad, sizeof(aad), sealed, VAULT_PQ_PLAIN_SIZE,
                                           sealed + VAULT_PQ_PLAIN_SIZE, VAULT_PQ_TAG_SIZE, plain);
    }
    if (err == ESP_OK) {
        uint8_t mode = plain[0], len = plain[1];
        uint8_t padding = 0;
        for (size_t i = 2u + len; len <= VAULT_PQ_PIN_MAX && i < sizeof(plain); i++) padding |= plain[i];
        if (mode > 1 || len == 0 || len > VAULT_PQ_PIN_MAX || padding ||
            memchr(plain + 2, 0, len)) {
            err = ESP_ERR_INVALID_ARG;
        } else {
            *read_only = mode == 1;
            memcpy(pin, plain + 2, len);
            pin[len] = 0;
        }
    }
    vault_secure_zero(ss, sizeof(ss));
    vault_secure_zero(okm, sizeof(okm));
    vault_secure_zero(plain, sizeof(plain));
    return err;
}

static esp_err_t seal(const uint8_t ek[VAULT_MLKEM768_PUBLICKEYBYTES],
                      bool read_only, const char *pin, size_t pin_len,
                      const uint8_t *coins, uint8_t request[VAULT_PQ_REQUEST_SIZE]) {
    if (!ek || !pin || !request || pin_len == 0 || pin_len > VAULT_PQ_PIN_MAX ||
        memchr(pin, 0, pin_len)) {
        return ESP_ERR_INVALID_ARG;
    }
    uint8_t ek_hash[32], ss[VAULT_MLKEM768_SSBYTES], okm[OKM_SIZE], aad[AAD_SIZE];
    uint8_t plain[VAULT_PQ_PLAIN_SIZE] = {0};
    plain[0] = read_only ? 1 : 0;
    plain[1] = (uint8_t)pin_len;
    memcpy(plain + 2, pin, pin_len);

    int ret = coins ? vault_mlkem768_enc_derand(request, ss, ek, coins)
                    : vault_mlkem768_enc(request, ss, ek);
    esp_err_t err = ret || sha256(ek, VAULT_MLKEM768_PUBLICKEYBYTES, ek_hash) ? ESP_FAIL : ESP_OK;
    if (err == ESP_OK) err = derive(ek_hash, ss, okm, aad);
    uint8_t *sealed = request + VAULT_MLKEM768_CIPHERTEXTBYTES;
    if (err == ESP_OK) {
        err = vault_crypto_aes_gcm_encrypt(okm, okm + VAULT_KEY_SIZE, VAULT_IV_SIZE,
                                           aad, sizeof(aad), plain, sizeof(plain),
                                           sealed, sealed + VAULT_PQ_PLAIN_SIZE, VAULT_PQ_TAG_SIZE);
    }
    vault_secure_zero(ss, sizeof(ss));
    vault_secure_zero(okm, sizeof(okm));
    vault_secure_zero(plain, sizeof(plain));
    if (err != ESP_OK) vault_secure_zero(request, VAULT_PQ_REQUEST_SIZE);
    return err;
}

esp_err_t vault_pq_seal(const uint8_t ek[VAULT_MLKEM768_PUBLICKEYBYTES],
                        bool read_only, const char *pin, size_t pin_len,
                        uint8_t request[VAULT_PQ_REQUEST_SIZE]) {
    return seal(ek, read_only, pin, pin_len, NULL, request);
}

esp_err_t vault_pq_seal_derand(const uint8_t ek[VAULT_MLKEM768_PUBLICKEYBYTES],
                               bool read_only, const char *pin, size_t pin_len,
                               const uint8_t coins[32],
                               uint8_t request[VAULT_PQ_REQUEST_SIZE]) {
    if (!coins) return ESP_ERR_INVALID_ARG;
    return seal(ek, read_only, pin, pin_len, coins, request);
}
