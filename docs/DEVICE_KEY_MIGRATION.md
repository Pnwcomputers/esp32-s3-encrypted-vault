# Device-bound key and media migration design

**Proposal only.** Current media still uses the legacy PIN-derived wrapping
format. The existing independent 128-bit recovery secret remains a separate
wrapper; no device binding is implemented by this document.

## Key separation and format

Use a unique, read-protected 256-bit HMAC key per unit in a dedicated ESP32-S3
eFuse key block with HMAC_UP purpose and the ESP-IDF HMAC API. Never read,
export or log the key. Hardware HMAC returns a software-visible digest;
it is not a secure enclave or a defense against arbitrary trusted-code
execution. Reserve a block only after a complete fuse allocation review
with Secure Boot digests and the flash encryption key. Provision and
read-protect this key before the default Secure Boot read-protection lock;
see [security plan](PRODUCTION_SECURITY.md#signing-and-custody). Keep NVS keys,
signing keys, device binding key, recovery secret and data encryption key
(DEK) in separate domains.

See the [candidate derivation and public test vectors](DEVICE_KDF_V2_REFERENCE.md) for a concrete proposed byte encoding and independent library comparison. Candidate for cryptographic review: use a password KDF with a per-wrapper
random salt, combine its output with a domain-separated device HMAC using
standard reviewed primitives, then derive a 256-bit wrapping key via HKDF.
Do not implement until the exact versioned encoding, KDF parameters,
domain labels, context binding, device identifier, salt, nonce, tag,
constant-time checks, size limits and independent vectors are approved.
Bind the wrapper version, algorithm identifiers and vault ID as associated
data. Check all lengths and supported versions before computation. Unknown
versions and device mismatch must not fall back to legacy PIN verification.
Recovery wraps the same current DEK under an independent high-entropy
secret; it must remain usable on a replacement unit or reviewed offline
reader without the old device's HMAC key. Existing offline tooling unwraps
a DEK but is not a complete reader of all current vault data.

## Shared online budget

Inventory web PIN, settings re-authentication, credential rotation,
recovery and BLE entry points. Every actual secret check must pass one
serialized policy gate. USB file/MSC service must never be an unlock oracle.
Reserve and durably commit an attempt before evaluating a credential;
do not evaluate when reservation fails. Interrupted attempts count
conservatively. Only after a verified success and durable state update
may a new session/export be granted. Reject syntactically invalid inputs
before reservation, but distinguish these from a real credential check.
Use bounded/saturating counters, full delay restart after reboot if no
trusted clock, explicit fault handling and a reviewed NVS endurance plan.
Do not clear enrollment or counters when storage errors occur. Review
rollback/replay of encrypted flash; confidentiality alone cannot detect
restoring a previous valid record. An eFuse counter per guess is not a
viable endurance design. Define the residual physical threat explicitly.
Current branch adds a pre-verification reservation in the shared runtime
(the pinned NVS API is called before the check; hardware durability is not
measured),
a detected-storage-fault latch and removes implicit NVS erase. On creation
or recovery-record absence, only the reservation is refunded. The real
power-cut behavior and endurance remain unverified. An attacker-controlled
card with a known valid credential can still clear the device-wide budget;
production must bind enrollment and the success/reset policy to an approved
vault identity and prevent arbitrary card substitution. Missing records
and flash replay remain unresolved.

## Migration and snapshot policy

The [read-only migration preflight](MIGRATION_PREFLIGHT.md) compares encrypted backup trees before migration. It does not authenticate or decrypt the data.

| Scenario | Required treatment |
| --- | --- |
| Routine credential change, no suspected compromise | Rewrap may be acceptable under stated threat model; old wrappers remain valid against old ciphertext encrypted with that DEK |
| Legacy PIN-only media promoted to device-bound protection | New random DEK and full authenticated re-encryption; old media/backups remain legacy-sensitive |
| Old wrapper, PIN, recovery key or DEK suspected exposed | New DEK and new wrappers/recovery secret; rotate all derived encryption domains; old copied plaintext/ciphertext cannot be recalled |
| Board replacement | Independent recovery credential unlocks old vault; migrate to a fresh DEK and bind to replacement device; verify before retiring original |

Proposed migration: require an authenticated maintenance session and
exclusive storage access with USB ejected. Use a second expendable
card/staging volume, preserve a verified backup, inventory both legacy
file containers and the encrypted FAT32 volume, create fresh DEK and
independent recovery wrapper, re-encrypt all live data and authenticated
metadata/journal using new key domains and safe fresh nonces. Verify
authenticated manifests and plaintext hashes before commit. Reboot and
test unlock via both intended paths; do not activate the new media
until verification succeeds. Record migration format and state, never
keys. A power failure before commit must leave the original intact. This is a
required property to test, not a guarantee of the proposed algorithm.
Do not silently downgrade or resume incompatible migration. No migration
implementation or atomic cross-card commit exists yet.

Retain old backups only under explicit legacy-risk policy, protected by
independent strong encryption/access controls, or retire them using
appropriate media sanitization. SD wear leveling means deletion, format
or overwrite is not proof of physical erasure. No change made today can
retroactively protect an adversary's old copy. Review rollback of cloned
media, nonce uniqueness across generations, and authenticated catalog/drive
consistency separately.

References: [existing key design](KEY_DESIGN.md), [recovery key](RECOVERY_KEY.md),
[ESP-IDF HMAC](https://docs.espressif.com/projects/esp-idf/en/v5.5.5/esp32s3/api-reference/peripherals/hmac.html),
[production security plan](PRODUCTION_SECURITY.md),
[engineering evidence audit](SECURITY_ENGINEERING_EVIDENCE.md).
