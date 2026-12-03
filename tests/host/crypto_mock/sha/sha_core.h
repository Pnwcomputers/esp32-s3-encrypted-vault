#pragma once
/* Host model of ESP-IDF's SHA engine API (mbedtls/port/include/sha/sha_core.h)
 * as used by the PBKDF2 engine path. Like the ESP32-S3 engine, the digest
 * state in memory is the big-endian digest bytes, a block is the raw 64
 * message bytes, and a block hashed with is_first_block starts from the
 * SHA-256 initial value. The compression itself is OpenSSL's. Calls are
 * counted and checked so tests can see the lock is held and released. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <openssl/sha.h>

typedef enum { MOCK_SHA1 = 0, MOCK_SHA2_224, SHA2_256 } esp_sha_type; /* OpenSSL owns the name SHA1 */

static SHA256_CTX s_mock_sha;
static int s_mock_sha_held, s_mock_sha_mode_set;
static unsigned long s_mock_sha_acquires, s_mock_sha_blocks;

static inline void esp_sha_acquire_hardware(void) {
    assert(!s_mock_sha_held);
    s_mock_sha_held = 1;
    s_mock_sha_mode_set = 0;
    s_mock_sha_acquires++;
}
static inline void esp_sha_release_hardware(void) {
    assert(s_mock_sha_held);
    s_mock_sha_held = 0;
}
static inline void esp_sha_set_mode(esp_sha_type type) {
    assert(s_mock_sha_held && type == SHA2_256);
    s_mock_sha_mode_set = 1;
}
static inline void esp_sha_block(esp_sha_type type, const void *block, bool is_first_block) {
    assert(s_mock_sha_held && s_mock_sha_mode_set && type == SHA2_256);
    assert(((uintptr_t)block & 3) == 0);
    if (is_first_block) SHA256_Init(&s_mock_sha);
    SHA256_Transform(&s_mock_sha, (const unsigned char *)block);
    s_mock_sha_blocks++;
}
static inline void esp_sha_read_digest_state(esp_sha_type type, void *state) {
    assert(s_mock_sha_held && type == SHA2_256);
    uint8_t *p = state;
    for (int i = 0; i < 8; i++) {
        uint32_t w = s_mock_sha.h[i];
        p[4 * i] = (uint8_t)(w >> 24); p[4 * i + 1] = (uint8_t)(w >> 16);
        p[4 * i + 2] = (uint8_t)(w >> 8); p[4 * i + 3] = (uint8_t)w;
    }
}
static inline void esp_sha_write_digest_state(esp_sha_type type, void *state) {
    assert(s_mock_sha_held && s_mock_sha_mode_set && type == SHA2_256);
    const uint8_t *p = state;
    for (int i = 0; i < 8; i++) {
        s_mock_sha.h[i] = ((uint32_t)p[4 * i] << 24) | ((uint32_t)p[4 * i + 1] << 16) |
                          ((uint32_t)p[4 * i + 2] << 8) | p[4 * i + 3];
    }
}
