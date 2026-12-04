/*
 * mlkem-native build configuration for the ESP32 Vault (MLK_CONFIG_FILE).
 *
 * One fixed parameter set (ML-KEM-768, FIPS 203), portable C only: no native
 * backends exist for Xtensa, and the vendored tree omits them. Every
 * internal function is static to the single compilation unit vault_mlkem.c.
 * Options not set here keep mlkem-native's defaults (see the upstream
 * mlkem/mlkem_native_config.h of the pinned release).
 */
#ifndef VAULT_MLKEM_CONFIG_H
#define VAULT_MLKEM_CONFIG_H

#define MLK_CONFIG_PARAMETER_SET 768
#define MLK_CONFIG_NAMESPACE_PREFIX vault_mlkem_impl
#define MLK_CONFIG_INTERNAL_API_QUALIFIER static
/* vault_mlkem.c wraps the public API, so it can be static too. */
#define MLK_CONFIG_EXTERNAL_API_QUALIFIER static

/* Pairwise consistency test on every key pair (one extra encaps + decaps),
 * so a faulty key pair is never offered. */
#define MLK_CONFIG_KEYGEN_PCT

/* Hardware RNG. esp_fill_random() draws from the ESP32-S3 RNG, which is a
 * true RNG while the RF subsystem (Wi-Fi/Bluetooth) or the bootloader entropy
 * source is enabled. This firmware keeps Wi-Fi and Bluetooth running. */
#define MLK_CONFIG_CUSTOM_RANDOMBYTES
#if !defined(__ASSEMBLER__)
#include <stddef.h>
#include <stdint.h>
#include "esp_random.h"
#include "src/sys.h"
static MLK_INLINE int mlk_randombytes(uint8_t *ptr, size_t len)
{
  esp_fill_random(ptr, len);
  return 0;
}
#endif

/* Large temporaries (the public matrix, noise vectors) come from the heap so
 * that keygen/decapsulation fit a modest task stack. Internal RAM is
 * preferred because these buffers hold secrets; PSRAM is the fallback. A
 * failed allocation makes the call return MLK_ERR_OUT_OF_MEMORY. */
#define MLK_CONFIG_CUSTOM_ALLOC_FREE
#if !defined(__ASSEMBLER__)
#if defined(ESP_PLATFORM)
#include "esp_heap_caps.h"
static inline void *vault_mlkem_alloc(size_t size)
{
  void *p = heap_caps_aligned_alloc(MLK_DEFAULT_ALIGN, size,
                                    MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  return p ? p : heap_caps_aligned_alloc(MLK_DEFAULT_ALIGN, size, MALLOC_CAP_8BIT);
}
#define VAULT_MLKEM_FREE(p) heap_caps_free(p)
#else
#include <stdlib.h>
static inline void *vault_mlkem_alloc(size_t size)
{
  return aligned_alloc(MLK_DEFAULT_ALIGN, size);
}
#define VAULT_MLKEM_FREE(p) free(p)
#endif
#define MLK_CUSTOM_ALLOC(v, T, N) \
  T *(v) = (T *)vault_mlkem_alloc(MLK_ALIGN_UP(sizeof(T) * (N)))
#define MLK_CUSTOM_FREE(v, T, N) VAULT_MLKEM_FREE(v)
#endif

#endif /* VAULT_MLKEM_CONFIG_H */
