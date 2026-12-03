/* Recovery key format and wrapping (firmware/main/vault_recovery.c).
 *   test_recovery selftest           all local checks
 *   test_recovery encode <hex32>     print the code for a 16-byte secret
 *   test_recovery create <hex64>     wrap a DEK, print the code
 *   test_recovery unwrap <code>      print the unwrapped DEK as hex
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "vault_recovery.h"

static void hex_in(const char *hex, uint8_t *out, size_t n) {
    assert(strlen(hex) == n * 2);
    for (size_t i = 0; i < n; i++) { unsigned v; assert(sscanf(hex + 2 * i, "%2x", &v) == 1); out[i] = (uint8_t)v; }
}
static void hex_out(const uint8_t *in, size_t n) { for (size_t i = 0; i < n; i++) printf("%02x", in[i]); printf("\n"); }

static void selftest(void) {
    assert(mkdir(VAULT_DIR, 0775) == 0 || access(VAULT_DIR, F_OK) == 0);
    uint8_t secret[16], back[16];
    char code[VAULT_RECOVERY_CODE_BUF], typed[64];

    /* Round trip, then the forgiving input forms people actually type. */
    for (int round = 0; round < 200; round++) {
        assert(vault_crypto_random(secret, sizeof(secret)) == ESP_OK);
        assert(vault_recovery_encode(secret, code) == ESP_OK);
        assert(strlen(code) == 35 && code[5] == '-' && code[29] == '-');
        assert(vault_recovery_decode(code, back) == ESP_OK && !memcmp(secret, back, 16));
        size_t n = 0;
        for (const char *p = code; *p; p++) {
            if (*p == '-') { typed[n++] = ' '; continue; }
            char c = *p;
            if (c == '0' && round % 2) c = 'o';
            else if (c == '1' && round % 3 == 0) c = 'l';
            else if (c == '1' && round % 3 == 1) c = 'I';
            else if (c >= 'A' && c <= 'Z' && round % 2) c = (char)(c - 'A' + 'a');
            typed[n++] = c;
        }
        typed[n] = 0;
        assert(vault_recovery_decode(typed, back) == ESP_OK && !memcmp(secret, back, 16));
    }

    /* Every single-character substitution is caught by the typo check. */
    for (int i = 0; i < 16; i++) secret[i] = (uint8_t)(i * 17 + 3);
    assert(vault_recovery_encode(secret, code) == ESP_OK);
    const char *alphabet = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
    for (size_t pos = 0; pos < strlen(code); pos++) {
        if (code[pos] == '-') continue;
        for (const char *a = alphabet; *a; a++) {
            if (*a == code[pos]) continue;
            strcpy(typed, code); typed[pos] = *a;
            assert(vault_recovery_decode(typed, back) == ESP_ERR_INVALID_CRC);
        }
    }
    /* Swapped neighbours too. */
    for (size_t pos = 0; pos + 1 < strlen(code); pos++) {
        if (code[pos] == '-' || code[pos + 1] == '-' || code[pos] == code[pos + 1]) continue;
        strcpy(typed, code); typed[pos] = code[pos + 1]; typed[pos + 1] = code[pos];
        assert(vault_recovery_decode(typed, back) == ESP_ERR_INVALID_CRC);
    }
    /* Wrong length or characters outside the alphabet. */
    strcpy(typed, code); typed[strlen(typed) - 1] = 0;
    assert(vault_recovery_decode(typed, back) == ESP_ERR_INVALID_ARG);
    snprintf(typed, sizeof(typed), "%sA", code);
    assert(vault_recovery_decode(typed, back) == ESP_ERR_INVALID_ARG);
    strcpy(typed, code); typed[0] = 'U';
    assert(vault_recovery_decode(typed, back) == ESP_ERR_INVALID_ARG);
    assert(vault_recovery_decode("", back) == ESP_ERR_INVALID_ARG);

    /* No recovery key yet. */
    vault_recovery_info_t info;
    uint8_t dek[32], out[32];
    assert(vault_recovery_info(&info) == ESP_OK && !info.present);
    assert(vault_recovery_unwrap(code, out) == ESP_ERR_NOT_FOUND);

    /* Create, unwrap, and the key ID matches what create reported. */
    char code1[VAULT_RECOVERY_CODE_BUF], code2[VAULT_RECOVERY_CODE_BUF], id1[VAULT_RECOVERY_ID_BUF], id2[VAULT_RECOVERY_ID_BUF];
    assert(vault_crypto_random(dek, sizeof(dek)) == ESP_OK);
    assert(vault_recovery_create(dek, code1, id1) == ESP_OK);
    assert(vault_recovery_info(&info) == ESP_OK && info.present && !strcmp(info.key_id, id1) && strlen(id1) == 9);
    assert(vault_recovery_unwrap(code1, out) == ESP_OK && !memcmp(out, dek, 32));
    struct stat st;
    assert(stat(VAULT_RECOVERY_PATH, &st) == 0 && st.st_size == (off_t)sizeof(vault_recovery_record_t));
    assert(sizeof(vault_recovery_record_t) == 108 && VAULT_RECOVERY_AAD_SIZE == 48);
    /* The DEK never appears in plaintext on the card. */
    FILE *fp = fopen(VAULT_RECOVERY_PATH, "rb"); uint8_t raw[108];
    assert(fp && fread(raw, 1, sizeof(raw), fp) == sizeof(raw)); fclose(fp);
    for (size_t i = 0; i + 32 <= sizeof(raw); i++) assert(memcmp(raw + i, dek, 32));

    /* A well-formed code that is not this card's key. */
    assert(vault_recovery_unwrap(code, out) == ESP_ERR_INVALID_STATE);
    for (int i = 0; i < 32; i++) assert(out[i] == 0);

    /* Replacing revokes the old code; no backup copy of the old record survives. */
    assert(vault_recovery_create(dek, code2, id2) == ESP_OK && strcmp(code1, code2));
    assert(vault_recovery_unwrap(code1, out) == ESP_ERR_INVALID_STATE);
    assert(vault_recovery_unwrap(code2, out) == ESP_OK && !memcmp(out, dek, 32));
    assert(access(VAULT_RECOVERY_PATH ".bak", F_OK) != 0 && access(VAULT_RECOVERY_PATH ".tmp", F_OK) != 0);

    /* Authenticated header: changing the key ID or iterations breaks the unwrap. */
    for (size_t off = 8; off < VAULT_RECOVERY_AAD_SIZE; off += 8) {
        uint8_t saved[108];
        fp = fopen(VAULT_RECOVERY_PATH, "rb"); assert(fread(saved, 1, 108, fp) == 108); fclose(fp);
        uint8_t bad[108]; memcpy(bad, saved, 108); bad[off] ^= 1;
        fp = fopen(VAULT_RECOVERY_PATH, "wb"); fwrite(bad, 1, 108, fp); fclose(fp);
        esp_err_t err = vault_recovery_unwrap(code2, out);
        assert(err == ESP_ERR_INVALID_STATE || err == ESP_FAIL);
        fp = fopen(VAULT_RECOVERY_PATH, "wb"); fwrite(saved, 1, 108, fp); fclose(fp);
    }
    assert(vault_recovery_unwrap(code2, out) == ESP_OK);

    /* Interrupted replace leaves only the backup: it is restored. */
    assert(rename(VAULT_RECOVERY_PATH, VAULT_RECOVERY_PATH ".bak") == 0);
    assert(vault_recovery_info(&info) == ESP_OK && info.present && !strcmp(info.key_id, id2));
    assert(vault_recovery_unwrap(code2, out) == ESP_OK);

    /* Truncated or foreign file is an error, not "no key". */
    assert(truncate(VAULT_RECOVERY_PATH, 50) == 0);
    assert(vault_recovery_unwrap(code2, out) == ESP_FAIL);
    assert(vault_recovery_info(&info) == ESP_FAIL);

    /* Remove. */
    assert(vault_recovery_remove() == ESP_OK);
    assert(vault_recovery_info(&info) == ESP_OK && !info.present);
    assert(vault_recovery_unwrap(code2, out) == ESP_ERR_NOT_FOUND);
    assert(vault_recovery_remove() == ESP_OK);
}

int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "selftest")) {
        selftest();
        printf("Recovery key checks passed (code format, typo check, wrap, replace, remove, tamper, interrupted replace)\n");
        return 0;
    }
    if (argc == 3 && !strcmp(argv[1], "encode")) {
        uint8_t s[16]; char code[VAULT_RECOVERY_CODE_BUF];
        hex_in(argv[2], s, 16); assert(vault_recovery_encode(s, code) == ESP_OK); printf("%s\n", code);
        return 0;
    }
    if (argc == 3 && !strcmp(argv[1], "create")) {
        uint8_t dek[32]; char code[VAULT_RECOVERY_CODE_BUF];
        assert(mkdir(VAULT_DIR, 0775) == 0 || access(VAULT_DIR, F_OK) == 0);
        hex_in(argv[2], dek, 32); assert(vault_recovery_create(dek, code, NULL) == ESP_OK); printf("%s\n", code);
        return 0;
    }
    if (argc == 3 && !strcmp(argv[1], "unwrap")) {
        uint8_t dek[32];
        esp_err_t err = vault_recovery_unwrap(argv[2], dek);
        if (err != ESP_OK) { printf("error %d\n", err); return 1; }
        hex_out(dek, 32);
        return 0;
    }
    fprintf(stderr, "usage: selftest | encode <hex32> | create <hex64> | unwrap <code>\n");
    return 2;
}
