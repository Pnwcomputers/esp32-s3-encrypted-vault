# Production access policy and acceptance evidence

All results below are **NOT RUN** until an actual operator records evidence
from each physical board. Host tests cannot certify fuses, boot, rollback,
radio behavior or physical tamper resistance. Use sacrificial units,
disposable media and reliable power. First boot of security-enabled firmware
can permanently change eFuses. Do not use ordinary web flashers for
security provisioning. No fuse-burning commands are included here.

## Proposed access policy

| State/service | Required production behavior |
| --- | --- |
| Unenrolled | Explicit supervised enrollment, no plaintext data or export |
| Locked | No CDC file service, MSC medium or plaintext; only approved authentication channel |
| Wi-Fi | Prefer disabled in steady state; if needed, authenticated provisioning window and reviewed secure transport; no HTTP-only production credential entry or always-visible password |
| BLE | Opt-in, bounded pairing window, authenticated LE Secure Connections, no plaintext PIN compatibility, explicitly approved bonds, revocation/re-enrollment policy |
| USB MSC | Explicit authorized export; enforce read-only at every write entry; eject before switching modes |
| USB CDC | Disabled by default in production; separate limited authenticated maintenance protocol if needed |
| Update | Locked, safely ejected, authorized maintenance only; signed app and board/version checks |
| Fault/tamper | Block new authentication and export; revoke active service according to reviewed dirty-write/zeroization policy |

Current firmware always starts SoftAP and HTTP; BLE off by default still
does not implement supervised bond enrollment. USB is enabled by default,
and its interfaces must be audited independently. These policy rows are
requirements, not current guarantees. A device without an enrolled
working transport must not be permanently locked out by provisioning;
test the enrollment and replacement recovery flow first.

See [transient communication buffer hardening](COMMUNICATION_BUFFER_HARDENING.md) for the implemented limited buffer cleanup and remaining interface work.

Review logging and memory: no PIN, recovery code, Wi-Fi PSK, token, DEK,
HMAC output, filenames, content, raw request/response or detailed
per-user activity in production logs. Current logs include SSID, timing
and diagnostics; BLE secret allocations may fall back to PSRAM. Inventory
HTTP/BLE buffers, USB CDC/MSC caches, LCD QR/password strings, journal,
temporary files, stack/heap and crash/core-dump paths. Explicitly wipe
sensitive buffers with supported secure-zero, constrain allocation,
disable core dumps and unnecessary console/debug paths in the reviewed
production profile. Verify with canary secrets and controlled fault tests.
Do not claim that zeroization removes every hardware copy. An unlocked
host can save or cache any plaintext previously received; locking cannot
recall it. USB write blocking does not prevent host reads/copies.

## Physical acceptance matrix

Repeat for Waveshare and original T-Dongle; no shared pass across variants.

| ID | Procedure and acceptance criterion | Status |
| --- | --- | --- |
| B01 | Record hardware revision, build config, bootloader/app/partition hashes and read-only fuse summary before provisioning; review key purposes and available blocks | NOT RUN |
| B02 | On sacrificial unit only, authorized production first boot; record post-boot fuse summary and compare against approved expected state; preserve logs with no secrets | NOT RUN |
| B03 | Valid signed update to inactive slot, correct board metadata, boot diagnostics and commit; old eligible app available before acceptance | NOT RUN |
| B04 | Tampered/unsigned/wrong-board image, interrupted transfer, interrupted first boot; reject without exporting data; recover via eligible slot or documented replacement path | NOT RUN |
| B05 | Rollback below approved security epoch refused; test an eligible same-epoch fallback and separately assess both slots unavailable | NOT RUN |
| B06 | Verify UART ROM, USB ROM, JTAG, USB CDC and USB MSC independently against approved service policy | NOT RUN |
| N01 | Blank, damaged, full, wrong-version and unreadable NVS; enrolled state never defaults or auto-erases; no unlock on fault | NOT RUN |
| N02 | Shared HTTP/BLE/recovery/settings retries; cut power before/during/after durable attempt reservation and successful reset; no lost attempt budget | NOT RUN |
| N03 | Restore stale flash state and stale SD copy; characterize rejection or residual replay exposure; no claim beyond evidence | NOT RUN |
| K01 | Card clone and different device: PIN-only unwrap refused for bound media; independent recovery works on replacement; no legacy fallback | NOT RUN |
| K02 | Migration interrupted at each stage; old media remains usable until commit; new DEK and all live encrypted data verified; old snapshots retain old risk | NOT RUN |
| A01 | Disabled AP/BLE/CDC/MSC do not provide unlock or plaintext; enrollment timeout, bond revocation, reset behavior | NOT RUN |
| A02 | Read-only USB host rejects writes, format and deletion; lock/eject and reconnect cannot resurrect export; active dirty write failure policy tested | NOT RUN |
| A03 | Canary scan of logs, temporary files, crash dumps, memory and diagnostics; no secret leaks within defined test scope | NOT RUN |
| A04 | On both boards test combined radio/USB loads, internal heap minimum and PSRAM policy; signed firmware fits both slots | NOT RUN |
| R01 | Lost device, lost PIN, lost signing key and failed OTA recovery drills with authorized operator; document irrecoverable states honestly | NOT RUN |

## Evidence record template

One record per trial: test ID, result (PASS / FAIL / BLOCKED / NOT RUN),
operator, UTC timestamp, board/model/revision and nonsecret unit ID,
SDK version and commit, firmware SHA-256, resolved configuration hash,
partition table hash, pre/post fuse summaries (redacted, no keys),
expected and observed behavior, power interruption point, eligible slot,
recovery action and outcome, logs/attachments reviewed for secrets.
Store records in restricted storage; publish only sanitized evidence.
Approval of a design or a host CI check is not a hardware pass.

See [hardware validation](HARDWARE_VALIDATION.md),
[production security](PRODUCTION_SECURITY.md) and
[device key migration](DEVICE_KEY_MIGRATION.md).
