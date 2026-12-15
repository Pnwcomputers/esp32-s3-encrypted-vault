# Reversible signed A/B OTA laboratory

**Isolated experiment, not the vault application.** This project exercises
the ESP-IDF OTA implementation on the same ESP32-S3 chip and proposed
partition layout, without mounting an SD card, starting radio services,
exporting storage or modifying vault credentials. Board names in this
experiment are signed build identifiers, not physical board attestation.
The two lab variants use the same console-only application; no LCD or
board-specific peripheral drivers have been exercised.

## Exact-version evidence

The pinned [ESP-IDF 5.5.5 OTA source](https://github.com/espressif/esp-idf/blob/v5.5.5/components/app_update/esp_ota_ops.c)
implements begin/write/end/abort, validation and OTA selection. End
consumes the handle on both success and failure; a new boot selection
validates the image again. Begin invalidates inactive OTA metadata when
rollback is enabled. Do not claim the overwritten inactive image remains
a fallback; the *running* accepted image is the fallback for this trial.

[Signed updates without hardware Secure Boot](https://docs.espressif.com/projects/esp-idf/en/v5.5.5/esp32s3/security/secure-boot-v2.html)
are supported. In RSA mode, the pinned [signature verification source](https://github.com/espressif/esp-idf/blob/v5.5.5/components/bootloader_support/src/secure_boot_v2/secure_boot_signatures_app.c)
uses key digests from the running app when hardware Secure Boot is off.
Only the first public key is used in this mode. The running app is assumed
trusted; an attacker with physical write access can replace it. The
[bootloader Kconfig](https://github.com/espressif/esp-idf/blob/v5.5.5/components/bootloader/Kconfig.projbuild)
does not offer RSA signature verification at every boot without hardware
Secure Boot. This experiment tests **update-time** verification, not a
hardware boot trust chain.

The [OTA documentation](https://docs.espressif.com/projects/esp-idf/en/v5.5.5/esp32s3/api-reference/system/ota.html)
describes NEW -> PENDING_VERIFY -> VALID on acceptance, INVALID on
explicit rejection, and ABORTED on reset before acceptance. The source
requires suitable prior OTA metadata or a factory image for explicit
rollback; this table has no factory image. Register and accept the runner
before staging a candidate. Do not assume blank OTA metadata is a valid
fallback.

## Build without flashing

Activate ESP-IDF **v5.5.5** on a development host. From the repository root:

```sh
bash firmware/ota_lab/build_lab.sh /tmp/vault-ota-lab-output
```

Choose a new output directory. The script generates disposable RSA-3072
keys in a temporary directory, builds a candidate and runner for each
board identifier, embeds the same-key candidate and wrong-board fixture
in the runner, and verifies each signed image using Espressif's espsecure
tool. Correct-key verification must succeed; wrong-key and modified
signature-block verification must fail. Resolved SDK options are checked
for the expected signature and rollback features and absence of hardware
Secure Boot, flash encryption and anti-rollback. Private keys are removed
on normal exit; deletion is not secure erasure and abrupt interruption
may leave the temporary directory. Never use a real signing key with this
script. A fresh invocation creates a different lab trust root.

The output contains per-board runner/candidate app, bootloader,
partition table, generated flash arguments, resolved configuration,
SHA-256 checksums and a lab public key. CI builds locally in its container
and does not publish the lab binaries. The normal release build remains
unchanged. The lab uses the proposed partition table offset 0x10000 and
OTA0 at 0x20000; **do not use the development vault flashing offsets**.

## Physical exercise (NOT RUN)

Use a spare blank ESP32-S3 unit without pre-existing security fuses or
valuable data. Remove its microSD card. This is a different partition
layout; restoring the vault afterwards requires an explicit development
reflash and may lose internal settings. Record board revision, read-only
fuse summary, build hashes and test results. This procedure assumes the
board's native USB Serial/JTAG console is accessible; that has not been
verified on either board. No hardware commands are executed by CI.

With the appropriate runner directory and its verified SHA256SUMS, use
the generated `flash_args` and the SDK's normal serial flashing workflow
for that exact build. Do not flash the candidate directory directly.
Use the same USB Serial/JTAG port for console input if exposed; if the
console is not available, stop and investigate the board wiring rather
than changing fuses. The lab has no TinyUSB storage interface.

1. From a fresh lab layout, observe the runner in OTA0. If it reports
   missing/undefined metadata, type `i` to select itself and reboot.
   When it reports PENDING_VERIFY, type `a` and verify VALID state on
   restart. No automatic acceptance is performed.
2. Type `t`: staging deliberately alters a signature-sector byte. Expect
   rejection and the configured boot partition to remain the runner.
3. Type `w`: the signed image from the other board identifier must pass
   SDK signature validation but fail the application's project-name
   check. The running/selected slot must remain the runner.
4. Type `u` to stage the correct signed candidate in the inactive slot.
   A successful result selects it, then type `n` to restart. Do not stage
   a second image while a candidate is already selected.
5. On candidate first boot, record PENDING_VERIFY. Type `r` to reject
   and reboot; expect the accepted runner to return. If the SDK reports
   rollback impossible, record failure and use the lab recovery path.
6. Repeat staging and restart; on the pending candidate type `n` without
   accepting. Record whether bootloader rolls back automatically.
7. Repeat and type `a` on the pending candidate. Restart and verify the
   candidate remains selected and VALID. To start a new trial, explicitly
   restore the runner and reset lab OTA metadata using the documented
   development recovery workflow; do not overwrite live vault NVS.
8. Repeat power interruptions during staging, after selection, and during
   pending boot with disposable units. Record actual slot, state, error
   and recovery result. Re-read fuse state and check for changes.

A baseline without valid metadata or two usable slots may not roll back.
If a lab image fails, use the normal development ROM download path only
if verified available and no security features are enabled. Do not claim
recovery from both invalid slots without testing. Hardware results must be
recorded separately for both boards.

## What is not implemented

- The lab accepts only pre-embedded test images, not external OTA uploads.
  Local console commands are explicit test control, **not authenticated
  maintenance**. There is no user credential, signed update manifest or
  production authorization policy.
- The lab does not validate the full vault application's health, storage,
  schema migration, USB, BLE or Wi-Fi. Manual acceptance is a lab control.
- Host signature checks are not execution of the device OTA path. Neither
  board's physical rollback or fuse state has been observed.
- No eFuse programming, flash/NVS encryption, hardware-backed wrapping,
  media migration or restrictive production build is introduced.

Next: integrate a bounded authenticated staging transport into the vault
only after review of the maintenance authorization, session lifecycle,
signed board identity and rollback health checks. See
[production security](PRODUCTION_SECURITY.md) and
[production acceptance](PRODUCTION_ACCEPTANCE.md).

Evidence date: 2026-12-14 Pacific time. Inspect the PR's actual `ota-lab`
job and resolved build outputs before claiming compilation/signature
verification passed. No physical test results exist for this experiment.
