/*
 * ML-KEM-768 (FIPS 203) for the ESP32 Vault, backed by the vendored
 * mlkem-native release (see README.md in this component).
 *
 * All functions return 0 on success and non-zero on failure. Outputs are
 * zeroized on failure. These calls use several KiB of stack; run them from a
 * task with VAULT_MLKEM_STACK_BYTES of headroom, never from the NimBLE host
 * task.
 */
#ifndef VAULT_MLKEM_H
#define VAULT_MLKEM_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define VAULT_MLKEM768_PUBLICKEYBYTES  1184 /* encapsulation key, ek */
#define VAULT_MLKEM768_SECRETKEYBYTES  2400 /* decapsulation key, dk */
#define VAULT_MLKEM768_CIPHERTEXTBYTES 1088
#define VAULT_MLKEM768_SSBYTES           32 /* shared secret */

/* Upper bound for the deepest of these calls on Xtensa and x86-64, with
 * margin. tests/run_checks.py measures the host figure. */
#define VAULT_MLKEM_STACK_BYTES 16384

int vault_mlkem768_keypair(uint8_t ek[VAULT_MLKEM768_PUBLICKEYBYTES],
                           uint8_t dk[VAULT_MLKEM768_SECRETKEYBYTES]);

/* Encapsulation (the phone's side). Used by the host tests; kept in the
 * firmware build because it is small and lets the device self-test. */
int vault_mlkem768_enc(uint8_t ct[VAULT_MLKEM768_CIPHERTEXTBYTES],
                       uint8_t ss[VAULT_MLKEM768_SSBYTES],
                       const uint8_t ek[VAULT_MLKEM768_PUBLICKEYBYTES]);

/* Decapsulation. A malformed or altered ciphertext does not fail: FIPS 203
 * implicit rejection returns a pseudorandom secret, so tampering shows up as
 * an authentication failure of whatever the secret keys. */
int vault_mlkem768_dec(uint8_t ss[VAULT_MLKEM768_SSBYTES],
                       const uint8_t ct[VAULT_MLKEM768_CIPHERTEXTBYTES],
                       const uint8_t dk[VAULT_MLKEM768_SECRETKEYBYTES]);

/* Deterministic variants for known-answer tests only (FIPS 203 ML-KEM.KeyGen_internal
 * with d || z, and ML-KEM.Encaps_internal with m). */
int vault_mlkem768_keypair_derand(uint8_t ek[VAULT_MLKEM768_PUBLICKEYBYTES],
                                  uint8_t dk[VAULT_MLKEM768_SECRETKEYBYTES],
                                  const uint8_t coins[64]);
int vault_mlkem768_enc_derand(uint8_t ct[VAULT_MLKEM768_CIPHERTEXTBYTES],
                              uint8_t ss[VAULT_MLKEM768_SSBYTES],
                              const uint8_t ek[VAULT_MLKEM768_PUBLICKEYBYTES],
                              const uint8_t coins[32]);

#ifdef __cplusplus
}
#endif

#endif /* VAULT_MLKEM_H */
