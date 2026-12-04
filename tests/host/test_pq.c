/* Post-quantum sealed unlock (VPQ1): the firmware's vault_pq.c with the
 * vendored mlkem-native, real OpenSSL SHA-256/AES-GCM underneath.
 *
 *   test_pq selftest                       built-in checks
 *   test_pq keygen SEED64                  print ek for a FIPS 203 seed d||z
 *   test_pq open SEED64 REQUEST            open a request; print "mode pin"
 *   test_pq seal EK MODE PIN COINS32       print a request
 *   test_pq hkdf SALT IKM INFO LEN         print HKDF-SHA256 output
 *   test_pq encaps EK                      print "shared-secret ciphertext"
 *
 * tests/run_checks.py drives the hex commands against tests/pq_reference.py,
 * an independent implementation on pyca/cryptography (OpenSSL's ML-KEM). */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include "vault_pq.c"

void esp_fill_random(void *p, size_t n) { assert(RAND_bytes(p, (int)n) == 1); }
void vault_secure_zero(void *p, size_t n) { OPENSSL_cleanse(p, n); }

static esp_err_t gcm(int enc, const uint8_t *key, const uint8_t *iv, size_t il,
                     const uint8_t *aad, size_t al, const uint8_t *in, size_t n,
                     uint8_t *out, uint8_t *tag, size_t tl) {
    EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
    int len, ok = EVP_CipherInit_ex(c, EVP_aes_256_gcm(), NULL, NULL, NULL, enc) == 1 &&
                  EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_SET_IVLEN, (int)il, NULL) == 1 &&
                  EVP_CipherInit_ex(c, NULL, NULL, key, iv, enc) == 1 &&
                  EVP_CipherUpdate(c, NULL, &len, aad, (int)al) == 1 &&
                  EVP_CipherUpdate(c, out, &len, in, (int)n) == 1;
    if (ok && !enc) ok = EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_SET_TAG, (int)tl, tag) == 1;
    int fin = ok && EVP_CipherFinal_ex(c, out + len, &len) == 1;
    if (fin && enc) fin = EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_GET_TAG, (int)tl, tag) == 1;
    EVP_CIPHER_CTX_free(c);
    if (!ok) return ESP_FAIL;
    return fin ? ESP_OK : (enc ? ESP_FAIL : ESP_ERR_INVALID_STATE);
}
esp_err_t vault_crypto_aes_gcm_encrypt(const uint8_t *k, const uint8_t *iv, size_t il, const uint8_t *a, size_t al,
                                       const uint8_t *in, size_t n, uint8_t *out, uint8_t *tag, size_t tl) {
    return gcm(1, k, iv, il, a, al, in, n, out, tag, tl);
}
esp_err_t vault_crypto_aes_gcm_decrypt(const uint8_t *k, const uint8_t *iv, size_t il, const uint8_t *a, size_t al,
                                       const uint8_t *in, size_t n, const uint8_t *tag, size_t tl, uint8_t *out) {
    return gcm(0, k, iv, il, a, al, in, n, out, (uint8_t *)tag, tl);
}

static size_t unhex(const char *s, uint8_t *out, size_t max) {
    size_t n = strlen(s);
    assert(n % 2 == 0 && n / 2 <= max);
    for (size_t i = 0; i < n / 2; i++) assert(sscanf(s + 2 * i, "%2hhx", &out[i]) == 1);
    return n / 2;
}
static void hex(const uint8_t *p, size_t n) {
    for (size_t i = 0; i < n; i++) printf("%02x", p[i]);
    putchar('\n');
}

/* Seal an arbitrary 66-byte plaintext, to test the vault's checks on
 * authentic but malformed requests. */
static void seal_raw(const vault_pq_offer_t *o, const uint8_t plain[VAULT_PQ_PLAIN_SIZE], uint8_t *req) {
    uint8_t ss[32], okm[OKM_SIZE], aad[AAD_SIZE];
    assert(vault_mlkem768_enc(req, ss, o->ek) == 0);
    assert(derive(o->ek_hash, ss, okm, aad) == ESP_OK);
    uint8_t *s = req + VAULT_MLKEM768_CIPHERTEXTBYTES;
    assert(vault_crypto_aes_gcm_encrypt(okm, okm + 32, 12, aad, sizeof(aad), plain, VAULT_PQ_PLAIN_SIZE,
                                        s, s + VAULT_PQ_PLAIN_SIZE, 16) == ESP_OK);
}

static void hkdf_case(const char *ikm, const char *salt, const char *info, const char *expect) {
    uint8_t i[80], s[80], f[80], e[82], out[82];
    size_t il = unhex(ikm, i, sizeof(i)), sl = unhex(salt, s, sizeof(s)),
           fl = unhex(info, f, sizeof(f)), el = unhex(expect, e, sizeof(e));
    assert(vault_pq_hkdf_sha256(sl ? s : NULL, sl, i, il, fl ? f : NULL, fl, out, el) == ESP_OK);
    assert(!memcmp(out, e, el));
}

static void selftest(void) {
    /* RFC 5869 Appendix A, test cases 1-3 (SHA-256). */
    hkdf_case("0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b", "000102030405060708090a0b0c",
              "f0f1f2f3f4f5f6f7f8f9",
              "3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56ecc4c5bf34007208d5b887185865");
    hkdf_case("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f"
              "202122232425262728292a2b2c2d2e2f303132333435363738393a3b3c3d3e3f"
              "404142434445464748494a4b4c4d4e4f",
              "606162636465666768696a6b6c6d6e6f707172737475767778797a7b7c7d7e7f"
              "808182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9f"
              "a0a1a2a3a4a5a6a7a8a9aaabacadaeaf",
              "b0b1b2b3b4b5b6b7b8b9babbbcbdbebfc0c1c2c3c4c5c6c7c8c9cacbcccdcecf"
              "d0d1d2d3d4d5d6d7d8d9dadbdcdddedfe0e1e2e3e4e5e6e7e8e9eaebecedeeef"
              "f0f1f2f3f4f5f6f7f8f9fafbfcfdfeff",
              "b11e398dc80327a1c8e7f78c596a49344f012eda2d4efad8a050cc4c19afa97c"
              "59045a99cac7827271cb41c65e590e09da3275600c2f09b8367793a9aca3db71"
              "cc30c58179ec3e87c14c01d5c1f3434f1d87");
    hkdf_case("0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b", "", "",
              "8da4e775a563c18f715f802a063c5a31b8a11f5c5ee1879ec3454e5f3c738d2d9d201395faa4b61a96c8");
    uint8_t okm[1];
    assert(vault_pq_hkdf_sha256(NULL, 0, okm, 1, NULL, 0, okm, 0) == ESP_ERR_INVALID_ARG);

    vault_pq_offer_t *offer = malloc(sizeof(*offer)), *other = malloc(sizeof(*other));
    uint8_t req[VAULT_PQ_REQUEST_SIZE], bad[VAULT_PQ_REQUEST_SIZE];
    char pin[VAULT_PQ_PIN_MAX + 1];
    bool ro;
    assert(offer && other && vault_pq_offer_create(offer) == ESP_OK && vault_pq_offer_create(other) == ESP_OK);
    assert(memcmp(offer->key_id, other->key_id, VAULT_PQ_KEY_ID_SIZE));

    /* Round trips: both modes, shortest and longest PIN, multibyte UTF-8. */
    const char *pins[] = {"1", "123456", "pässwörd ✓",
                          "123456789012345678901234567890123456789012345678901234567890123"};
    for (size_t i = 0; i < sizeof(pins) / sizeof(pins[0]); i++) {
        for (int mode = 0; mode < 2; mode++) {
            assert(vault_pq_seal(offer->ek, mode, pins[i], strlen(pins[i]), req) == ESP_OK);
            memset(pin, 0x7f, sizeof(pin));
            assert(vault_pq_open(offer, req, sizeof(req), &ro, pin) == ESP_OK);
            assert(ro == mode && !strcmp(pin, pins[i]));
        }
    }
    /* Seal rejects what the vault would reject. */
    char longpin[65];
    memset(longpin, '9', 64); longpin[64] = 0;
    assert(vault_pq_seal(offer->ek, 0, longpin, 64, req) == ESP_ERR_INVALID_ARG);
    assert(vault_pq_seal(offer->ek, 0, "", 0, req) == ESP_ERR_INVALID_ARG);
    assert(vault_pq_seal(offer->ek, 0, "a\0b", 3, req) == ESP_ERR_INVALID_ARG);

    /* Length, tampering anywhere, and the wrong key pair. */
    assert(vault_pq_seal(offer->ek, 1, "123456", 6, req) == ESP_OK);
    assert(vault_pq_open(offer, req, sizeof(req) - 1, &ro, pin) == ESP_ERR_INVALID_SIZE);
    size_t spots[] = {0, 500, VAULT_MLKEM768_CIPHERTEXTBYTES - 1, VAULT_MLKEM768_CIPHERTEXTBYTES,
                      VAULT_MLKEM768_CIPHERTEXTBYTES + 30, VAULT_PQ_REQUEST_SIZE - 1};
    for (size_t i = 0; i < sizeof(spots) / sizeof(spots[0]); i++) {
        memcpy(bad, req, sizeof(req));
        bad[spots[i]] ^= 0x01;
        memset(pin, 0x7f, sizeof(pin));
        assert(vault_pq_open(offer, bad, sizeof(bad), &ro, pin) == ESP_ERR_INVALID_STATE);
    }
    assert(vault_pq_open(other, req, sizeof(req), &ro, pin) == ESP_ERR_INVALID_STATE);
    assert(vault_pq_open(offer, req, sizeof(req), &ro, pin) == ESP_OK && ro && !strcmp(pin, "123456"));

    /* Authentic but malformed plaintexts. */
    uint8_t plain[VAULT_PQ_PLAIN_SIZE];
    struct { uint8_t mode, len; int fill, extra_at; } cases[] = {
        {2, 6, '1', -1}, {0, 0, 0, -1}, {0, 64, '1', -1}, {0, 255, '1', -1},
        {0, 6, '1', 10}, {0, 6, '1', VAULT_PQ_PLAIN_SIZE - 1}, {0, 6, 0, -1},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        memset(plain, 0, sizeof(plain));
        plain[0] = cases[i].mode;
        plain[1] = cases[i].len;
        for (size_t j = 0; j < cases[i].len && 2 + j < sizeof(plain); j++) plain[2 + j] = (uint8_t)cases[i].fill;
        if (cases[i].extra_at >= 0) plain[cases[i].extra_at] = 'x';
        seal_raw(offer, plain, bad);
        assert(vault_pq_open(offer, bad, sizeof(bad), &ro, pin) == ESP_ERR_INVALID_ARG);
    }
    /* A full-length PIN in a well-formed plaintext still opens. */
    memset(plain, 0, sizeof(plain));
    plain[1] = 63;
    memset(plain + 2, 'z', 63);
    seal_raw(offer, plain, bad);
    assert(vault_pq_open(offer, bad, sizeof(bad), &ro, pin) == ESP_OK && strlen(pin) == 63 && !ro);

    vault_pq_offer_wipe(offer);
    for (size_t i = 0; i < sizeof(*offer); i++) assert(((uint8_t *)offer)[i] == 0);
    free(offer);
    free(other);
    puts("Post-quantum unlock checks passed (RFC 5869 HKDF, ML-KEM-768 round trips, tamper, malformed)");
}

int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "selftest")) {
        selftest();
        return 0;
    }
    static vault_pq_offer_t offer;
    uint8_t seed[64], coins[32], req[VAULT_PQ_REQUEST_SIZE], ek[VAULT_MLKEM768_PUBLICKEYBYTES];
    if (argc == 3 && !strcmp(argv[1], "keygen")) {
        assert(unhex(argv[2], seed, sizeof(seed)) == 64);
        assert(vault_pq_offer_create_derand(&offer, seed) == ESP_OK);
        hex(offer.ek, sizeof(offer.ek));
        return 0;
    }
    if (argc == 4 && !strcmp(argv[1], "open")) {
        assert(unhex(argv[2], seed, sizeof(seed)) == 64);
        assert(vault_pq_offer_create_derand(&offer, seed) == ESP_OK);
        size_t n = unhex(argv[3], req, sizeof(req));
        char pin[VAULT_PQ_PIN_MAX + 1];
        bool ro;
        esp_err_t err = vault_pq_open(&offer, req, n, &ro, pin);
        if (err == ESP_OK) printf("%d %s\n", ro, pin);
        else printf("error %d\n", (int)err);
        return 0;
    }
    if (argc == 6 && !strcmp(argv[1], "seal")) {
        assert(unhex(argv[2], ek, sizeof(ek)) == sizeof(ek));
        assert(unhex(argv[5], coins, sizeof(coins)) == 32);
        assert(vault_pq_seal_derand(ek, atoi(argv[3]), argv[4], strlen(argv[4]), coins, req) == ESP_OK);
        hex(req, sizeof(req));
        return 0;
    }
    if (argc == 6 && !strcmp(argv[1], "hkdf")) {
        uint8_t s[128], i[128], f[128], out[255];
        size_t sl = unhex(argv[2], s, sizeof(s)), il = unhex(argv[3], i, sizeof(i)), fl = unhex(argv[4], f, sizeof(f));
        size_t n = (size_t)atoi(argv[5]);
        assert(n <= sizeof(out) && vault_pq_hkdf_sha256(s, sl, i, il, f, fl, out, n) == ESP_OK);
        hex(out, n);
        return 0;
    }
    if (argc == 3 && !strcmp(argv[1], "encaps")) {
        uint8_t ct[VAULT_MLKEM768_CIPHERTEXTBYTES], ss[VAULT_MLKEM768_SSBYTES];
        assert(unhex(argv[2], ek, sizeof(ek)) == sizeof(ek));
        assert(vault_mlkem768_enc(ct, ss, ek) == 0);
        for (size_t i = 0; i < sizeof(ss); i++) printf("%02x", ss[i]);
        putchar(' ');
        hex(ct, sizeof(ct));
        return 0;
    }
    fprintf(stderr, "usage: see the comment at the top of test_pq.c\n");
    return 2;
}
