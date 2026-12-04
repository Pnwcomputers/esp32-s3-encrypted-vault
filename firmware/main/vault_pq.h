#ifndef VAULT_PQ_H
#define VAULT_PQ_H

/*
 * Post-quantum sealed unlock request (protocol "VPQ1"). See docs/POST_QUANTUM.md.
 *
 * The vault offers a fresh, single-use ML-KEM-768 encapsulation key. The
 * phone encapsulates to it and seals the unlock request (mode + PIN, padded
 * to a fixed length) with AES-256-GCM under a key derived from the ML-KEM
 * shared secret:
 *
 *   key_id   = SHA-256(ek)[0..7]
 *   okm      = HKDF-SHA256(salt = SHA-256(ek), ikm = shared secret,
 *                          info = VAULT_PQ_INFO, L = 44)
 *   key      = okm[0..31], nonce = okm[32..43]
 *   aad      = "VPQ1" || key_id
 *   plain    = mode u8 (0 read/write, 1 read-only) || PIN length u8 (1..63)
 *              || PIN UTF-8 bytes || zero padding to 64 bytes   (66 bytes)
 *   request  = ML-KEM ciphertext (1088) || GCM ciphertext (66) || tag (16)
 *
 * Each key pair opens at most one request, so the derived key and nonce are
 * used exactly once. This layer runs inside the BLE LE Secure Connections
 * link, so reading the PIN requires breaking both ML-KEM-768 and P-256 ECDH.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "vault_mlkem.h"

#ifdef __cplusplus
extern "C" {
#endif

#define VAULT_PQ_MAGIC           "VPQ1"
#define VAULT_PQ_INFO            "esp32-vault ble-pq-unlock v1"
#define VAULT_PQ_KEY_ID_SIZE     8
#define VAULT_PQ_PIN_MAX         63
#define VAULT_PQ_PIN_FIELD       64
#define VAULT_PQ_PLAIN_SIZE      (2 + VAULT_PQ_PIN_FIELD)
#define VAULT_PQ_TAG_SIZE        16
#define VAULT_PQ_REQUEST_SIZE    (VAULT_MLKEM768_CIPHERTEXTBYTES + VAULT_PQ_PLAIN_SIZE + VAULT_PQ_TAG_SIZE)

typedef struct {
    uint8_t ek[VAULT_MLKEM768_PUBLICKEYBYTES];
    uint8_t dk[VAULT_MLKEM768_SECRETKEYBYTES];
    uint8_t ek_hash[32];
    uint8_t key_id[VAULT_PQ_KEY_ID_SIZE];
} vault_pq_offer_t;

/* Fresh key pair from the hardware RNG. Wipes the offer on failure. */
esp_err_t vault_pq_offer_create(vault_pq_offer_t *offer);
/* Same from fixed coins (d || z); known-answer tests only. */
esp_err_t vault_pq_offer_create_derand(vault_pq_offer_t *offer, const uint8_t coins[64]);
void vault_pq_offer_wipe(vault_pq_offer_t *offer);

/*
 * Decapsulate and open a sealed request. On success writes the mode and a
 * NUL-terminated PIN (caller wipes it). Returns ESP_ERR_INVALID_SIZE for a
 * wrong length, ESP_ERR_INVALID_STATE when authentication fails (tampering,
 * wrong key pair) and ESP_ERR_INVALID_ARG for an authentic but malformed
 * plaintext. The caller must discard the offer after one call, whatever the
 * result.
 */
esp_err_t vault_pq_open(const vault_pq_offer_t *offer,
                        const uint8_t *request, size_t request_len,
                        bool *read_only, char pin[VAULT_PQ_PIN_MAX + 1]);

/* The phone's side: seal a request to an encapsulation key. The vault does
 * not call this; it is here for the host tests and the device self-test. */
esp_err_t vault_pq_seal(const uint8_t ek[VAULT_MLKEM768_PUBLICKEYBYTES],
                        bool read_only, const char *pin, size_t pin_len,
                        uint8_t request[VAULT_PQ_REQUEST_SIZE]);
/* Deterministic variant (coins = ML-KEM encapsulation randomness m). */
esp_err_t vault_pq_seal_derand(const uint8_t ek[VAULT_MLKEM768_PUBLICKEYBYTES],
                               bool read_only, const char *pin, size_t pin_len,
                               const uint8_t coins[32],
                               uint8_t request[VAULT_PQ_REQUEST_SIZE]);

/* HKDF-SHA256 (RFC 5869), exposed for its known-answer tests. */
esp_err_t vault_pq_hkdf_sha256(const uint8_t *salt, size_t salt_len,
                               const uint8_t *ikm, size_t ikm_len,
                               const uint8_t *info, size_t info_len,
                               uint8_t *okm, size_t okm_len);

#ifdef __cplusplus
}
#endif

#endif /* VAULT_PQ_H */
