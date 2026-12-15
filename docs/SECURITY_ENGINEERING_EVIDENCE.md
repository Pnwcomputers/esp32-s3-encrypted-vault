# Security engineering evidence audit

Audit date: 2026-12-14 Pacific time (2026-12-15 UTC). Scope: the changes in
[PR #29](https://github.com/Pnwcomputers/esp32-s3-encrypted-vault/pull/29),
not a complete independent security audit of the vault. Initial reviewed PR
head: `2a693340561e6fc0c9eaec4234ea27955e632612`. Later audit commits must
be evaluated by their own CI results; a previous green run is not evidence
that a later commit passed.

## Primary evidence and corrections

| Finding | Direct evidence | Result |
| --- | --- | --- |
| Boot trust and signing | [ESP-IDF 5.5.5 Secure Boot v2](https://docs.espressif.com/projects/esp-idf/en/v5.5.5/esp32s3/security/secure-boot-v2.html) | RSA-3072/PSS capability supported; no secure boot code/profile enabled in this PR |
| Key provisioning order | Same guide, Restrictions and Burning read-protected keys | HMAC read protection must precede the default Secure Boot lock; corrected design sequence |
| Download restrictions | Same guide, Restrictions; [flash encryption](https://docs.espressif.com/projects/esp-idf/en/v5.5.5/esp32s3/security/flash-encryption.html) | ROM USB-OTG serial/DFU path disabled by either security feature; no promise that the remaining physical recovery interfaces are accessible |
| HMAC_UP | [ESP-IDF 5.5.5 HMAC](https://docs.espressif.com/projects/esp-idf/en/v5.5.5/esp32s3/api-reference/peripherals/hmac.html) | Upstream HMAC result is available to software; key derivation construction remains unspecified and unreviewed |
| NVS encryption | [ESP-IDF 5.5.5 NVS encryption](https://docs.espressif.com/projects/esp-idf/en/v5.5.5/esp32s3/api-reference/storage/nvs_encryption.html) | Flash-encryption-protected key partition is supported; NVS keys partition is 4 KiB and marked encrypted; no NVS encryption activated here |
| Retry storage semantics | [NVS API](https://docs.espressif.com/projects/esp-idf/en/v5.5.5/esp32s3/api-reference/storage/nvs_flash.html), [nvs_api.cpp at v5.5.5](https://github.com/espressif/esp-idf/blob/v5.5.5/components/nvs_flash/src/nvs_api.cpp), [nvs_handle_simple.cpp at v5.5.5](https://github.com/espressif/esp-idf/blob/v5.5.5/components/nvs_flash/src/nvs_handle_simple.cpp) | API requires set and commit; pinned implementation writes during set and commit checks handle validity. Errors may be reported after data was written; do not infer unchanged flash from a failed API call. |
| NVS errors | [nvs.h at v5.5.5](https://github.com/espressif/esp-idf/blob/v5.5.5/components/nvs_flash/include/nvs.h) | Missing namespace/entry is distinct from wrong type or bad handle. Test double now uses the actual relevant NVS error values. |
| OTA acceptance and anti-rollback | [ESP-IDF 5.5.5 OTA](https://docs.espressif.com/projects/esp-idf/en/v5.5.5/esp32s3/api-reference/system/ota.html), [Kconfig](https://docs.espressif.com/projects/esp-idf/en/v5.5.5/esp32s3/api-reference/kconfig-reference.html) | Normal acceptance may advance the floor; former slot may cease to be bootable. Replacing the fallback before accepting the new image sacrifices old rollback protection. Explicitly test policy; no OTA implementation. |
| Partition rules | [ESP-IDF 5.5.5 partition tables](https://docs.espressif.com/projects/esp-idf/en/v5.5.5/esp32s3/api-guides/partition-tables.html), [gen_esp32part.py at v5.5.5](https://github.com/espressif/esp-idf/blob/v5.5.5/components/partition_table/gen_esp32part.py) | Added actual SDK generator invocation to CI in secure-v2 validation mode. No change to selected development table. A successful conversion does not establish bootloader or signed app size fit. |

## Code findings and test scope

- `main.c`: earlier change stopped automatic NVS erase but still initialized
  configuration before retry-state validation. Now retry state is checked
  first. Failure stops app service initialization; this is source-reviewed,
  not a tested physical boot or guarantee about ROM interfaces.
- `vault_config.c`: earlier default regeneration could hide unexpected
  namespace errors, unreadable/invalid current settings and failed initial
  persistence. Corrected these paths; current blobs of supported historical
  sizes still migrate. Legacy per-key reads and absent-record compatibility
  remain separate issues. No immutable enrollment marker exists.
- `vault_runtime.c`: set/commit must succeed before returning permission
  to perform a credential check. Detected storage fault latches the current
  boot closed to new credential checks. On reboot it re-reads actual stored
  state; there is no durable fault latch or replay protection. A set error
  can leave either old or new state depending on the actual flash failure.
- `vault_web.c`: PIN verification, settings checks and recovery requests
  are routed through the reservation path. A successful recovery can change
  the PIN on SD before final retry-state persistence; a failure at that point
  denies a new session but does not undo the PIN change. Credential rotation
  also performs a second verification of the already accepted old PIN
  inside storage, under the same serialized request, not a separately
  admitted guess. Existing sessions are not forcibly revoked.
- `vault_ble.c`: worker holds the same runtime gate and routes unlock
  through the same reservation. Reviewed in source; no native BLE worker
  execution coverage or radio testing established by the host suite.
- `vault_msc.c`: MSC operations are distinct from unlock requests.
  Existing authenticated web sessions and existing USB exports are not
  revoked by the retry fault latch. Do not claim all service paths are
  disabled at runtime after a retry fault.
- `tests/host/support.c`: existing `host_commit_fail` flag actually failed
  set before commit. Added distinct open, read, set and synthetic commit API
  error cases; the latter models an API error after a successful set, not
  actual flash commit failure. Tests check KDF call count on denied request,
  persisted reservation in mock across runtime reinitialization and
  malformed/current-config read and write failures. Mock mutex and storage
  do not simulate real scheduling, flash wear, brownouts or power cuts.

## Executed evidence and limits

The original reviewed head had a successful sanitized host test job
([run 49486592238](https://github.com/Pnwcomputers/esp32-s3-encrypted-vault/actions/runs/49486592238),
job 152342756402). Retrieved logs reported all host checks passed (25 Python
checks plus native regressions and crypto/drive tests). This is historical
evidence only. Use the latest [PR checks](https://github.com/Pnwcomputers/esp32-s3-encrypted-vault/pull/29/checks)
for the audit commits, including new error cases and partition validation.
A host test is not physical NVS persistence evidence, and the regular
firmware build is not a Secure Boot/flash-encryption build.

The local audit environment did not have ESP-IDF installed or network
access to raw GitHub downloads, so the actual SDK generator is delegated
to the existing pinned SDK CI container. Its result must be read before
reporting success. The generator checks the layout, not the signed image
sizes or actual fuse settings. CI does not run any programming commands.

Remaining design choices (not factual claims): exact flash encryption key
width, number of signing roots, bootloader reservation and OTA slot sizing,
maintenance transport and board identity metadata, device-bound wrapper
specification, enrollment anchor, replay model, key migration transaction
and logging/zeroization policy. No irreversible provisioning performed.
See [production acceptance](PRODUCTION_ACCEPTANCE.md) for physical tests;
all physical entries are NOT RUN.
