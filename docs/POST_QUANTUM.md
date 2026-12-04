# Post-quantum posture

This page says which parts of the vault a future quantum computer could
weaken, and describes the post-quantum Bluetooth unlock that closes the only
public-key gap. Development build: the design has host tests and
cross-implementation checks, but it has not yet been validated on hardware or
reviewed independently.

## Where quantum computers matter

Shor's algorithm breaks public-key cryptography (RSA, elliptic-curve
Diffie-Hellman, ECDSA). Grover's algorithm only speeds up brute force against
symmetric keys and hashes, so it roughly halves their bit strength.
AES-256 keeps about 128 bits of security, and NIST treats even AES-128 as
meeting its lowest post-quantum security category. Traffic recorded today can
be decrypted later if it relied on public-key exchange ("harvest now, decrypt
later").

| Layer | Cryptography | Quantum exposure |
|---|---|---|
| Files, catalog and USB drive on the SD card | AES-256-GCM, random 256-bit data key | None in practice (symmetric) |
| PIN → wrapping key | PBKDF2-HMAC-SHA256 | None from quantum. The real limit is a short PIN against offline guessing ([THREAT_MODEL.md](THREAT_MODEL.md)) |
| Recovery key | Random 128-bit secret, AES-256-GCM wrap | Grover brings it to ~64-bit *quantum* work, run serially. NIST does not consider 128-bit symmetric keys quantum-vulnerable |
| Web unlock | HTTP inside WPA2-PSK (random per-device password) | No public-key step, so no quantum-specific gap |
| **Bluetooth unlock** | LE Secure Connections pairing = **P-256 ECDH** | **Was exposed:** a recording of an unlock could reveal the PIN once P-256 falls. **Now sealed with ML-KEM-768** (below) |
| Firmware integrity | Secure Boot not enabled | Out of scope here. ESP32-S3 Secure Boot V2 uses classical RSA-3072 signatures, and Espressif's post-quantum bootloader verification does not cover the S3 |

## Post-quantum Bluetooth unlock (VPQ1)

Bluetooth unlock is **off by default** (Device settings → *Bluetooth unlock*).
When on, the vault advertises only while it is locked.

The phone never sends the PIN as plain characteristic data. For each unlock:

1. The phone writes `OFFER`. The vault generates a **fresh ML-KEM-768 key
   pair** (NIST FIPS 203, from the hardware RNG, with a pairwise consistency
   test), and the phone reads the 1184-byte encapsulation key in fragments.
2. The phone checks the key against its 8-byte ID, encapsulates a 32-byte
   shared secret to it, and derives a single-use key and nonce with
   HKDF-SHA256.
3. The phone seals `mode ‖ PIN length ‖ PIN ‖ zero padding` (always 66 bytes,
   so the PIN length does not leak) with AES-256-GCM and writes
   `ciphertext ‖ sealed PIN` in fragments.
4. The vault decapsulates, verifies, **erases the key pair**, and runs the
   usual unlock with the shared retry delay.

All of this runs **inside** the existing authenticated LE Secure Connections
link (passkey shown on the LCD). Reading the PIN therefore requires breaking
**both** ML-KEM-768 and P-256. That is the same hybrid idea as the
X25519 + ML-KEM-768 key exchange that browsers use for TLS. The key pair is
per unlock and is erased after one use or when the link drops, so a later
compromise of the device exposes no past unlocks (forward secrecy).

### Format

```
ek_hash = SHA-256(ek)             key_id = ek_hash[0..7]
okm     = HKDF-SHA256(salt = ek_hash, ikm = shared_secret,
                      info = "esp32-vault ble-pq-unlock v1", L = 44)
key     = okm[0..31]              nonce = okm[32..43]
aad     = "VPQ1" || key_id
plain   = mode u8 (0 read/write, 1 read-only) || PIN length u8 (1..63)
          || PIN UTF-8 bytes || zeros to 64 bytes                 (66 bytes)
request = ML-KEM ciphertext (1088) || AES-GCM(plain) (66) || tag (16)   = 1170 bytes
```

### GATT characteristic `399c1003-bc55-482d-a8a2-5fe1776146a1`

Read and write, both requiring the encrypted, authenticated link with a
16-byte key. The ATT MTU must be at least **247**. Every fragment then fits one
PDU, so no long reads, long writes or prepare queues are used.

| Operation | Bytes | Meaning |
|---|---|---|
| Write `OFFER` | `01` | Erase any previous key pair and generate a new one |
| Read | `state u8, count u8, key_id[8], index u8, length u8, data[length]` | Each read returns the next encapsulation-key fragment (200 bytes, the last 184). `state`: 0 none, 1 generating (read again), 2 ready, 3 used, 4 failed |
| Write `REQUEST` | `02, index u8, data` | Request fragments 0-5 in order (200 bytes each, the last 170). The last one starts decryption |

Application ATT errors: `0x80` MTU below 247, `0x81` unlock in progress,
`0x82` fragment out of order or wrong size (partial request discarded),
`0x83` no ready key pair. Afterwards, read the result characteristic
`399c1002` as before. Result 8 means the sealed request failed
authentication or was malformed. It does not count as a wrong PIN.

The legacy plaintext characteristic `399c1001` is compiled out unless
`CONFIG_VAULT_BLE_LEGACY_PIN_UNLOCK` is enabled (menuconfig →
*ESP32 Vault Bluetooth unlock*). Leave it off: while it exists, a recorded
legacy unlock stays exposed.

## Implementations

| Side | ML-KEM-768 | Rest |
|---|---|---|
| Firmware | [mlkem-native](../firmware/components/mlkem_native/README.md) v2.1.0, portable C, vendored unmodified | `firmware/main/vault_pq.c` (HKDF over mbedTLS SHA-256, AES-GCM through `vault_crypto`) and `vault_ble.c` |
| Android | BouncyCastle `bcprov-jdk18on` 1.84 lightweight API (Android does not expose ML-KEM to apps) | `android/.../PqUnlock.java` (JCA HMAC/AES-GCM) |
| Reference | pyca/cryptography ≥ 48 (OpenSSL's ML-KEM) | `tests/pq_reference.py` |

`python tests/run_checks.py` (with `tests/requirements.txt` installed) checks:

- RFC 5869 HKDF vectors.
- Round trips, tampering at every region, the wrong key pair, and malformed
  but authentic plaintexts.
- That firmware key generation from a FIPS 203 seed matches OpenSSL byte for
  byte.
- That OpenSSL-sealed requests open in the firmware, and firmware-sealed
  requests open in OpenSSL.
- That the Android app's Java code seals requests that both the firmware and
  OpenSSL open.

## Costs and limits

- ML-KEM runs once per unlock. Key generation (with its consistency test) and
  decapsulation take on the order of tens of milliseconds at 240 MHz. The
  vault logs both, so this is measured on hardware. File transfers are
  unaffected.
- RAM: about 4.8 KB of key pair and request buffers while an unlock is in
  progress, plus temporary ML-KEM heap buffers. Internal RAM is preferred
  because they hold secrets. The unlock worker stack grew from 8 KB to 12 KB.
- This protects the PIN in transit. It does not make a weak PIN safe against
  offline guessing from a copied card, and it does not authenticate the
  firmware. A malicious firmware image could still capture the PIN.
- The mlkem-native C code is constant-time by design. Side-channel and
  fault-injection resistance on the ESP32-S3 has not been evaluated.
