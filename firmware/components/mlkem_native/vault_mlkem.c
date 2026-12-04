/*
 * Single compilation unit for the vendored mlkem-native (ML-KEM-768 only).
 * mlkem_native.c pulls in every C source of the library; with the config in
 * vault_mlkem_config.h all of its symbols are static, and only the wrappers
 * below are exported.
 */
#define MLK_CONFIG_FILE "vault_mlkem_config.h"
#include "mlkem/mlkem_native.c"

/* mlkem_native.c undefines its internal macros at the end; the API header
 * declares the namespaced functions again for the wrappers. */
#include "mlkem/mlkem_native.h"
#include "vault_mlkem.h"

_Static_assert(VAULT_MLKEM768_PUBLICKEYBYTES == MLKEM768_PUBLICKEYBYTES, "ek size");
_Static_assert(VAULT_MLKEM768_SECRETKEYBYTES == MLKEM768_SECRETKEYBYTES, "dk size");
_Static_assert(VAULT_MLKEM768_CIPHERTEXTBYTES == MLKEM768_CIPHERTEXTBYTES, "ct size");
_Static_assert(VAULT_MLKEM768_SSBYTES == MLKEM768_BYTES, "ss size");

int vault_mlkem768_keypair(uint8_t ek[VAULT_MLKEM768_PUBLICKEYBYTES],
                           uint8_t dk[VAULT_MLKEM768_SECRETKEYBYTES])
{
  return vault_mlkem_impl_keypair(ek, dk);
}

int vault_mlkem768_enc(uint8_t ct[VAULT_MLKEM768_CIPHERTEXTBYTES],
                       uint8_t ss[VAULT_MLKEM768_SSBYTES],
                       const uint8_t ek[VAULT_MLKEM768_PUBLICKEYBYTES])
{
  return vault_mlkem_impl_enc(ct, ss, ek);
}

int vault_mlkem768_dec(uint8_t ss[VAULT_MLKEM768_SSBYTES],
                       const uint8_t ct[VAULT_MLKEM768_CIPHERTEXTBYTES],
                       const uint8_t dk[VAULT_MLKEM768_SECRETKEYBYTES])
{
  return vault_mlkem_impl_dec(ss, ct, dk);
}

int vault_mlkem768_keypair_derand(uint8_t ek[VAULT_MLKEM768_PUBLICKEYBYTES],
                                  uint8_t dk[VAULT_MLKEM768_SECRETKEYBYTES],
                                  const uint8_t coins[64])
{
  return vault_mlkem_impl_keypair_derand(ek, dk, coins);
}

int vault_mlkem768_enc_derand(uint8_t ct[VAULT_MLKEM768_CIPHERTEXTBYTES],
                              uint8_t ss[VAULT_MLKEM768_SSBYTES],
                              const uint8_t ek[VAULT_MLKEM768_PUBLICKEYBYTES],
                              const uint8_t coins[32])
{
  return vault_mlkem_impl_enc_derand(ct, ss, ek, coins);
}
