# Device-bound wrapping KDF v2 candidate

**Status: exact candidate derivation and public test vectors, not an approved
cryptographic design or a firmware/media format.** The current vault still
uses its existing PIN wrapper. No device key is provisioned or read by this
work. The reference script is a test oracle, never a tool for real secrets.

## Verified hardware interface

ESP-IDF v5.5.5 [esp_hmac.h](https://github.com/espressif/esp-idf/blob/v5.5.5/components/esp_hw_support/include/esp_hmac.h)
defines `esp_hmac_calculate(hmac_key_id_t, const void *, size_t, uint8_t *)`.
The API uses HMAC-SHA-256 in upstream mode, accepts a message and length,
and produces 32 software-visible bytes. Its key ID selects one of six
eFuse key blocks with upstream purpose. The [HMAC guide](https://docs.espressif.com/projects/esp-idf/en/v5.5.5/esp32s3/api-reference/peripherals/hmac.html)
documents the purpose and read-protection model. Do not pass software key
bytes to this API. A real adapter must verify the provisioned key purpose,
read protection and failure return; any error denies unwrap, never falls
back to the legacy format. Provisioning order is covered in
[production security](PRODUCTION_SECURITY.md).

## Candidate protocol bytes

Inputs: 32-byte unique device HMAC key (test oracle only), 16-byte random
vault ID, 16-byte random per-wrapper salt, credential UTF-8 bytes (6–63
bytes, no embedded NUL, no normalization), unsigned 32-bit iteration count
encoded big-endian. The reference limits count to 1–1,000,000 to prevent
unbounded fixture work. This is not a chosen device policy; the fixture
uses 10,000 only to reproduce a vector. Select and measure a substantially
reviewed cost policy on each board before implementing the wrapper.

All concatenations below have fixed field sizes or explicit terminal NUL
domain labels. No implicit C struct layout, locale, character encoding or
byte order is permitted. Every HMAC and KDF digest is SHA-256.

```text
P   = PBKDF2-HMAC-SHA256(PIN, salt, rounds, 32)
CTX = ASCII("PNWC-Vault/wrap/v2") || 00 || vault_id || salt || BE32(rounds)
D   = HMAC-SHA256(device_key, CTX || P)
PRK = HKDF-Extract(salt, D)
KEK = HKDF-Expand(PRK, ASCII("PNWC-Vault/KEK/v2") || 00 || vault_id, 32)
```

The candidate uses PBKDF2 as specified in [RFC 8018](https://www.rfc-editor.org/rfc/rfc8018.html)
and [NIST SP 800-132](https://csrc.nist.gov/pubs/sp/800/132/final), HMAC
and [RFC 5869](https://www.rfc-editor.org/rfc/rfc5869.html) HKDF. This is
a project-specific composition, not a standardized combined KDF. The
domain strings, ordering and use of salt are explicit design choices
requiring cryptographic review. Matching vectors establish reproducibility,
not resistance to an attacker.

A future authenticated wrapper must bind its format version, algorithm
identifiers, vault ID, salt, iteration count and nonce to the GCM
authentication context, and independently validate all lengths and limits.
The on-media encoding, nonce strategy, DEK generation, migration, recovery
wrapper and rollback policy are not specified here. Do not implement
a write-compatible media format based solely on this KDF draft.

## Public known-answer fixture

All bytes are public and deliberately predictable. Do not reuse them in
a real vault.

| Field | Value (hex unless noted) |
| --- | --- |
| Device key | `000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f` |
| Vault ID | `101112131415161718191a1b1c1d1e1f` |
| Salt | `202122232425262728292a2b2c2d2e2f` |
| PIN | ASCII `123456` |
| Rounds | 10000 (fixture only) |
| P | `f82c9b078b4c0e9f05f1aa6c289107f0b3d76b6b1d9896e22dcd35c62fb0868b` |
| D | `a0c1053d5e0d04c18c61e9c346e0702fa9fa349234c57cc300ce4ab34ea95024` |
| PRK | `094ab535ac1219e24f74ac9569f6d0b9fe5af4233a4441bf500787cc0f1d0428` |
| KEK | `8834e2d240c821ae93c240ef23dc6f00fbe188c51148c53b14023a9204ca99db` |

Initial vector generation was executed using Python hashlib/hmac, OpenSSL
3.5.5 command-line KDF/HMAC, and the independent libgcrypt 1.11.0 C API.
All intermediate values matched between Python and libgcrypt; the OpenSSL
CLI independently matched P, D and KEK. Python and OpenSSL may share a
crypto provider, so they alone would not constitute independent
implementation evidence. The libgcrypt check does use a separate library.

Reproduce from the repository root on Linux with Python 3 and libgcrypt:

```sh
python tests/test_device_kdf_reference.py
```

The native CI suite requires the independent libgcrypt check. The
portable Python suite checks the fixed vector and negative parameters.
Tests compare changed PIN/device/vault/salt/cost with the fixture and
check input bounds. These are deterministic correctness cases, not a
security proof, firmware test, hardware HMAC exercise or timing test.

## Implementation and enrollment dependencies

- The real device adapter should call the exact SDK HMAC function only
  after the shared authentication reservation, using a provisioned key
  selected by reviewed lifecycle state. Never expose a general HMAC oracle.
- Enrollment must bind approved vault identity and key generation to the
  device. A known credential on an arbitrary replacement card must not
  clear another vault's retry budget. Neither this KDF nor NVS encryption
  prevents flash/media replay by itself.
- Review secret buffer placement, zeroization and API error behavior on
  both boards. The upstream digest is software-visible. No secure enclave
  claim is made.
- The independent recovery path must not depend on the old device key.
  A legacy-to-bound upgrade requires new DEK and re-encryption under the
  proposed migration policy. Old snapshots remain sensitive.
- Add independent review, full wrapper vectors, format rejection, real
  hardware HMAC comparison using a disposable known-key unit and board
  measurements before integrating the scheme. No such device test has
  been run.

See [key design](KEY_DESIGN.md), [device key migration](DEVICE_KEY_MIGRATION.md)
and [production acceptance](PRODUCTION_ACCEPTANCE.md).
