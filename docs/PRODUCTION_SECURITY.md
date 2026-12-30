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
| 2: protected boot | Secure Boot v2, release flash encryption and encrypted NVS with all hardware key purposes and read protections planned first | Reviewed configuration, signed images, provisioned lab HMAC key (if testing binding on this unit), recovery decision |
| 3: device-bound data keys | Reviewed wrapper format, per-unit hardware key, persistent shared attempt accounting, migration | Independent crypto review, test vectors and power-cut testing |
| 4: production policy | Explicit enrollment, AP/BLE/USB policy, redacted logging and lifecycle | Both hardware variants and negative tests |
| 5: manufacturing | Repeatable authorized provisioning and per-unit evidence | Separate sacrificial units; independent review before release |

Stages are dependencies, not claims of completion. Stage 2 and stage 3 have a hardware dependency: a unit intended for device binding must have its HMAC key provisioned and read-protected before the default Secure Boot read-protection lock. The wrapper software can be developed later; the irreversible fuse sequence cannot. A unit provisioned without that key may need replacement. The reversible signed-app lab may use ESP-IDF signed-app verification without hardware Secure Boot; this does not defend against replacement of the verifier itself. Stage 0 in this branch
removes startup auto-erase, refuses unexpected retry-state read errors, and
latches authentication closed on detected retry write errors. The shared
runtime now requires successful NVS set and commit calls before credential
verification in web, settings/recovery and BLE paths. The intended effect
is that interruption after successful reservation consumes it. Host tests
model that sequence; physical NVS power interruption is not tested. Successful authentication clears the reservation
only after a successful persistence operation. A newly created vault does
not clear the prior budget. This is not rollback-resistant storage, and
hardware power-cut testing is still required. Already-authorized sessions
are not forcibly revoked on a retry-write fault; new credential-derived
sessions/exports are refused. Startup now checks retry state before configuration initialization, stops
on a malformed or unreadable current settings blob, unexpected namespace
open errors or failed initial settings persistence. Legacy per-key fallback
and absent-record compatibility still need review and an independent
lifecycle marker for enrolled units.

## Boot, partitions and update design

An isolated [reversible OTA laboratory](OTA_LAB.md) exercises SDK update-time signature checks and explicit trial acceptance/rejection without enabling hardware Secure Boot. It is not integrated into the vault or an authenticated update transport.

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
`firmware/sdkconfig.defaults.two_slot` builds the vault in it, with its own
build directory. The CI job `two-slot` does that for both boards, checks with
`tools/check_flash_layout.py` that each unsigned application fits its 6 MiB slot
and that the normal builds keep the released table and addresses, and doesn't
publish the images. They have never been flashed.
CI invokes the pinned ESP-IDF partition generator with offset 0x10000,
16 MB limit and secure-v2 checks; see the workflow output for its result.
That step checks the CSV only. Actual signed bootloader/app sizes (including
padding/signatures) remain unverified; do not treat the 6 MiB slots or 64 KiB
bootloader reservation as measured requirements.
Do not use the development browser-flasher offsets for this layout. Neither
the development defaults nor the release packager is switched to this table.

The separate [hardware configuration contract](HARDWARE_SECURITY_CONFIGURATION.md) defines and checks the proposed exact SDK symbols without activating them. Candidate release profile: separate build directory/config; secure boot v2,
external signing, release encryption, encrypted NVS, rollback enabled,
production logging and core dumps disabled, JTAG disabled. The ROM download
policy is deliberately undecided until recovery testing: disabling download
permanently may make a failed bootloader or both failed slots unrecoverable;
secure download is restricted ROM functionality, not a signed application
recovery service. Test the actual UART and USB ROM paths and the application
USB CDC/MSC paths separately. Espressif documents that enabling Secure Boot or flash encryption disables
ROM USB-OTG serial-emulation/DFU updates. That is distinct from application
USB OTG/TinyUSB and USB Serial/JTAG; test the board's actual wiring and fuse
policy. Release flash encryption with a non-exported device key also limits
host-side reflashing; keeping a ROM path is not proof of recovery. Do not
enable irreversible options until reviewed.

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
Its ESP32-S3 eFuse security-version field has 16 bits (Kconfig can use fewer).
Increasing the floor can make the previous slot ineligible. The normal
ESP-IDF acceptance call can update that eFuse floor; this is not a separate
arbitrary delayed write. With two slots, replacing the old fallback before
acceptance may itself sacrifice rollback. Define and test the exact sequence,
including same-epoch updates, and accept the explicit recovery gap or provide
another verified recovery path before increasing the epoch. A/B rollback cannot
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
first. Reserve key blocks only after checking the per-unit fuse summary. ESP32-S3
has six key blocks and up to three Secure Boot digests. AES-XTS flash
protection can consume one key block (XTS-AES-128) or two (XTS-AES-256);
plus one independent HMAC_UP key and up to three digest blocks, the proposed
budget is five or six blocks respectively, assuming no existing usage.
This is arithmetic, not a fuse allocation. Select the flash key scheme and
rotation policy after inventory. By default Secure Boot locks further key
read-protection; plan and provision read-protected HMAC before the lock.
Espressif documents the simultaneous first-boot flash-encryption exception.
Do not leave the read-protection lock open merely for convenience.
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

- [ESP-IDF 5.5 security workflows](https://docs.espressif.com/projects/esp-idf/en/v5.5.5/esp32s3/security/security-features-enablement-workflows.html)
- [Secure Boot v2](https://docs.espressif.com/projects/esp-idf/en/v5.5.5/esp32s3/security/secure-boot-v2.html)
- [Flash encryption](https://docs.espressif.com/projects/esp-idf/en/v5.5.5/esp32s3/security/flash-encryption.html)
- [NVS encryption](https://docs.espressif.com/projects/esp-idf/en/v5.5.5/esp32s3/api-reference/storage/nvs_encryption.html)
- [OTA and rollback](https://docs.espressif.com/projects/esp-idf/en/v5.5.5/esp32s3/api-reference/system/ota.html)
- [Pinned-version Kconfig reference](https://docs.espressif.com/projects/esp-idf/en/v5.5.5/esp32s3/api-reference/kconfig-reference.html)

Reviewed against exact-version primary sources on 2026-12-14 (Pacific time).
See [engineering evidence audit](SECURITY_ENGINEERING_EVIDENCE.md) for
specific code, source and test limitations. Confirm resolved Kconfig, chip
revision, fuse allocation and hardware behavior before enabling security.
