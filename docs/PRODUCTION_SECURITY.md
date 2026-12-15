# Production security engineering plan

**Status: design and development hardening, not production firmware.** Applies to the
Waveshare ESP32-S3-LCD-1.47 and original LILYGO T-Dongle-S3. No irreversible
provisioning, signing-key generation or physical testing is authorized by this
document. Existing release images remain development images. Never flash a
security-enabled experimental bootloader on an ordinary user device.

## Architecture and release gates

| Stage | Required result | Gate |
| --- | --- | --- |
| 0: persistent state | No implicit NVS erase; authentication storage faults deny new sessions | Host fault injection and both target builds |
| 1: reversible OTA lab | A/B signed update transport and health checks; known-good rollback | Disposable hardware, no irreversible fuse changes |
| 2: protected boot | Secure Boot v2, release flash encryption and encrypted NVS with a documented key allocation | Reviewed production configuration, signed images, recovery decision |
| 3: device-bound data keys | Reviewed wrapper format, per-unit hardware key, persistent shared attempt accounting, migration | Independent crypto review, test vectors and power-cut testing |
| 4: production policy | Explicit enrollment, AP/BLE/USB policy, redacted logging and lifecycle | Both hardware variants and negative tests |
| 5: manufacturing | Repeatable authorized provisioning and per-unit evidence | Separate sacrificial units; independent review before release |

Stages are dependencies, not claims of completion. The reversible signed-app lab may use ESP-IDF signed-app verification without hardware Secure Boot; this does not defend against replacement of the verifier itself. Stage 0 in this branch
removes startup auto-erase, refuses unexpected retry-state read errors, and
latches authentication closed on detected retry write errors. The shared
runtime now durably reserves an attempt before credential verification in
web, settings/recovery and BLE paths; interruption after a successful
reservation consumes it. Successful authentication clears the reservation
only after a successful persistence operation. A newly created vault does
not clear the prior budget. This is not rollback-resistant storage, and
hardware power-cut testing is still required. Already-authorized sessions
are not forcibly revoked on a retry-write fault; new credential-derived
sessions/exports are refused. Existing settings fallback logic and missing retry-record compatibility
are not acceptable for enrolled production units.

## Boot, partitions and update design

Use the ESP-IDF 5.5.5 Secure Boot v2 implementation (RSA-3072/PSS) and its signed application
format; the ROM authenticates the bootloader, which authenticates applications.
Use the vendor-supported release flash encryption mode with a unique
device-generated key; choose NVS encryption separately. For the first candidate,
use the flash-encryption-protected NVS key partition rather than spend a separate
HMAC block on NVS. Do not mark ordinary NVS as a generic encrypted partition.
NVS encryption protects confidentiality, not erasure or replay resistance.

The active table has one factory app and cannot support the intended A/B
rollback policy. The inactive design in [partition proposal](../firmware/partitions.production.proposed.csv)
assumes 16 MiB flash and a partition table at 0x10000, leaving additional room
for a signed bootloader. This is a design input, not a supported build layout.
Validate with the pinned ESP-IDF partition generator, the actual signed image
sizes (including padding/signature) and generated flash arguments for both boards.
Do not use the development browser-flasher offsets for this layout. Neither
the development defaults nor CI/release packager is switched to this table.

Candidate release profile: separate build directory/config; secure boot v2,
external signing, release encryption, encrypted NVS, rollback enabled,
production logging and core dumps disabled, JTAG disabled. The ROM download
policy is deliberately undecided until recovery testing: disabling download
permanently may make a failed bootloader or both failed slots unrecoverable;
secure download is restricted ROM functionality, not a signed application
recovery service. Test the actual UART and USB ROM paths and the application
USB CDC/MSC paths separately. Do not assume USB JTAG, USB OTG and UART have
the same behavior. Do not enable irreversible options until reviewed.

Proposed update path: locally authorized maintenance session, vault locked,
USB volume safely ejected, card backed up; transfer signed app to the
inactive OTA slot over a dedicated authenticated maintenance channel (candidate
USB service, separate from file exports). Verify board/product identity,
length, signed metadata and version policy before activation. Use the ESP-IDF
OTA API and signature checks; a SHA-256 download hash is not authorization.
Never expose a general raw-flash or arbitrary command service. No update
implementation exists yet. On first boot of a pending image, validate security
state, configuration schema, storage and essential service health without
requiring user secrets or exporting plaintext. Mark valid only after health
checks; otherwise roll back to an eligible signed previous image. Test with
and without a card. No destructive schema migration before acceptance.
Use anti-rollback security version for security epochs, not every release.
Its ESP32-S3 eFuse security-version field has at most 16 bits in the cited SDK; do not spend it on every release. Increasing the version can make the previous
slot ineligible; stage a reviewed fallback at the new epoch and test the
specific interruption windows before raising the floor. A/B rollback cannot
recover both invalid slots or a broken bootloader. If no independently
verified service path remains, replace the unit and recover data with the
independent recovery credential. Do not promise universal unbricking.

## Signing and custody

Separate development, lab and production signing roots. No production
private key in Git, CI variables, release archives, developer laptops or
logs. Use an offline signing station or compatible HSM-backed signer, with
access control, dual approval, verified unsigned build digests, signed artifact
and release-manifest checks, audit records, encrypted offline backup and
periodic restoration drills. Only public verification material may be
published. Use product/board-specific signed metadata and an allowlist;
the common ESP32-S3 chip ID is insufficient. Record signer identity and
artifact digests, not secrets. Test revocation and replacement with lab keys
first. Reserve key blocks only after checking the per-unit fuse summary;
ESP32-S3 has a finite number of key blocks and Secure Boot digest slots.
A recovery signing key is not the user's vault recovery key. Document a
compromise response, release freeze, verified replacement signing path
and retirement if the trust roots are exhausted.

## Enrollment and failure policy

Distinguish unprovisioned manufacturing state from enrolled device state
using an independently anchored, reviewed lifecycle marker. Do not interpret
missing or invalid configuration, BLE bonds, NVS keys or attempt counter
as an unenrolled device. Enrolled units with such faults enter a locked
service state; no Wi-Fi/BLE unlock or USB export, and no default regeneration.
Require authenticated authorized maintenance, not merely a reset button.
Design recovery of security state before making it immutable. Keep the
current development format compatible; do not silently migrate it.

Use [device binding and migration](DEVICE_KEY_MIGRATION.md) and
[production acceptance](PRODUCTION_ACCEPTANCE.md) as release dependencies.

## Source references

- [ESP-IDF 5.5 security workflows](https://docs.espressif.com/projects/esp-idf/en/release-v5.5/esp32s3/security/security-features-enablement-workflows.html)
- [Secure Boot v2](https://docs.espressif.com/projects/esp-idf/en/release-v5.5/esp32s3/security/secure-boot-v2.html)
- [Flash encryption](https://docs.espressif.com/projects/esp-idf/en/release-v5.5/esp32s3/security/flash-encryption.html)
- [NVS encryption](https://docs.espressif.com/projects/esp-idf/en/release-v5.5/esp32s3/api-reference/storage/nvs_encryption.html)
- [OTA and rollback](https://docs.espressif.com/projects/esp-idf/en/release-v5.5/esp32s3/api-reference/system/ota.html)
- [Pinned-version Kconfig reference](https://docs.espressif.com/projects/esp-idf/en/v5.5.5/esp32s3/api-reference/kconfig-reference.html)

Reviewed 2026-12-14. Confirm exact resolved Kconfig, chip revision, fuse
allocation and SDK behavior before approving the production profile.
