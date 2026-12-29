# Security development roadmap: continuation

> The order of work across the whole project is in [TODO.md](../TODO.md). This page keeps the full security backlog behind it. Pull requests 35 and 36 were merged after the checkpoint below was written.

This is the working backlog for the next development session and subsequent
software implementation. It complements the [security architecture](PRODUCTION_SECURITY.md)
and [acceptance matrix](PRODUCTION_ACCEPTANCE.md); it does not replace their
hardware gates or imply that a proposal has been implemented.

## Resume checkpoint

Recorded at the end of the development session (December 2026). Before
starting, read current `main`, open pull requests and their exact-head CI
results. Do not rely on this snapshot as live status.

| Increment | Repository evidence | Status at checkpoint |
| --- | --- | --- |
| Persistent authentication foundation | [PR 29](https://github.com/Pnwcomputers/esp32-s3-encrypted-vault/pull/29), [evidence audit](SECURITY_ENGINEERING_EVIDENCE.md) | Merged; post-merge CI passed |
| Reversible A/B signed OTA lab | [PR 30](https://github.com/Pnwcomputers/esp32-s3-encrypted-vault/pull/30), [lab instructions](OTA_LAB.md) | Merged; four lab builds and host signature positive/negative checks passed; device execution not tested |
| Candidate device-bound KDF | [PR 31](https://github.com/Pnwcomputers/esp32-s3-encrypted-vault/pull/31), [exact specification and vectors](DEVICE_KDF_V2_REFERENCE.md) | Merged; reference vectors passed independent library comparison; firmware adapter and independent design review remain open |
| Versioned retry state | [PR 32](https://github.com/Pnwcomputers/esp32-s3-encrypted-vault/pull/32), [retry schema](RETRY_STATE_VERSIONING.md) | Merged; host tests passed; no immutable enrollment or replay resistance |
| Migration preflight | [PR 33](https://github.com/Pnwcomputers/esp32-s3-encrypted-vault/pull/33), [preflight](MIGRATION_PREFLIGHT.md) | Merged; CI passed; byte-level comparison only |
| Transient communication buffers | [PR 34](https://github.com/Pnwcomputers/esp32-s3-encrypted-vault/pull/34), [buffer hardening](COMMUNICATION_BUFFER_HARDENING.md) | Merged; CI passed; full interface policy and memory audit incomplete |
| Inactive hardware configuration contract | [PR 35](https://github.com/Pnwcomputers/esp32-s3-encrypted-vault/pull/35) | Open and mergeable at checkpoint; updated CI still running; synthetic checks are not actual SDK resolution |

## 1. Authenticated OTA and signed releases — start here

- [ ] Inspect the current firmware startup, runtime gate, configuration,
  storage, USB, BLE and web ownership paths; review the exact ESP-IDF
  v5.5.5 OTA API/source and current lab results.
- [ ] Implement a separate reversible A/B vault build profile. Preserve
  normal release offsets and defaults. Verify generated flash arguments,
  signed image sizes and slot fit for each board.
- [ ] Specify signed release metadata: exact encoding, product and board
  identity, version/security epoch, artifact length and digest, signer
  trust and downgrade/rollback policy. Provide signed/invalid fixtures,
  offline signing instructions and independent verification.
- [ ] Implement bounded authenticated maintenance transport and staging
  under exclusive access, with safe eject, lock and session handling.
  No general flash-write service. Reject wrong board, unauthorized,
  truncated, oversized, stale, tampered and wrong-key updates.
- [ ] Implement pending-image health checks and acceptance/rejection,
  with no destructive migration before acceptance. Define recovery when
  a previous image is absent or ineligible.
- [ ] Exercise update state transitions and failure injection on the host;
  build and verify both targets with disposable signing keys. Physical
  update and rollback exercises remain a separate gate.

References: [OTA lab](OTA_LAB.md), [security plan](PRODUCTION_SECURITY.md),
[ESP-IDF v5.5.5 OTA API](https://docs.espressif.com/projects/esp-idf/en/v5.5.5/esp32s3/api-reference/system/ota.html).

## 2. Device-bound cryptographic implementation

- [ ] Review the candidate KDF composition and parameter policy against
  primary cryptographic standards and exact SDK HMAC source. Request
  independent design review; test-vector agreement alone is not approval.
- [ ] Implement a C derivation module and hardware HMAC_UP adapter with
  explicit error propagation, no legacy fallback, bounded inputs and
  secret zeroization. Use an injectable host adapter and public fixtures;
  no actual key provisioning.
- [ ] Define a versioned authenticated wrapper: exact bytes, algorithm
  identifiers, vault identity, generation, salt, iteration count, nonce,
  tag, associated data and independent recovery wrapper.
- [ ] Add cross-implementation vectors, malformed input and mutation tests,
  wrong-device and wrong-credential cases, and compile both boards.
  Measure cost and HMAC behavior on disposable units later.

References: [KDF reference](DEVICE_KDF_V2_REFERENCE.md), [key design](KEY_DESIGN.md),
[device migration](DEVICE_KEY_MIGRATION.md).

## 3. Enrollment and access policies

- [ ] Specify lifecycle states and an independent enrollment anchor;
  distinguish fresh, enrolled, damaged and explicitly authorized recovery.
- [ ] Bind approved vault identity and key generation to shared retry
  accounting; do not reset the budget after authentication of unrelated
  media. Preserve missing-state and storage-fault protections.
- [ ] Implement enrollment, replacement, recovery, session revocation and
  reset policy; explicitly document replay limitations.
- [ ] Test transitions, invalid state, interrupted initialization,
  card substitution and error paths. Use mock persistence for software
  tests; physical power-loss and replay exercises remain unverified.

References: [retry state](RETRY_STATE_VERSIONING.md),
[threat model](THREAT_MODEL.md), [production security](PRODUCTION_SECURITY.md).

## 4. Offline recovery and migration engine

- [ ] Inventory exact current metadata, encrypted file/index containers,
  USB volume root, allocation maps, segment records and journal formats.
- [ ] Implement a complete authenticated read-only desktop reader for
  legacy files and USB drive images. Verify lengths, tags, identities and
  journal state; never silently repair or modify source media.
- [ ] Generate interoperable fixtures with existing firmware code and
  compare recovered content. Test tampering, truncation, missing records,
  allocation inconsistencies and interrupted journal scenarios.
- [ ] Implement separate-destination migration with a fresh random DEK,
  fresh wrappers and nonce domains, authenticated re-encryption and
  destination verification. Design recoverable transaction state and
  interruption handling; preserve the original until both unlock and
  recovery paths have been verified.
- [ ] Test interrupted migration and retry/resume on synthetic data.
  No automatic in-place conversion of user media. Old snapshots remain
  sensitive.

References: [preflight](MIGRATION_PREFLIGHT.md), [USB drive](USB_DRIVE.md),
[recovery key](RECOVERY_KEY.md), [migration design](DEVICE_KEY_MIGRATION.md).

## 5. Communication and memory hardening

- [ ] Audit actual dependencies between USB CDC and MSC initialization;
  implement independently configurable Wi-Fi AP, BLE, CDC and MSC policies
  with a usable authorized enrollment and maintenance path.
- [ ] Define authenticated encrypted control transport, explicit BLE bond
  enrollment/revocation, session expiry, safe eject, lock and fault behavior.
- [ ] Review temporary files, web/USB/radio buffers, PSRAM/internal RAM,
  logging, crash dumps and display diagnostics. Extend zeroization and
  allocation controls without claiming all copies can be erased.
- [ ] Add tests for disabled services, denied requests, malformed frames,
  token lifetime, disconnect and allocation failure. Both board builds
  must pass; hardware interface, DMA, timing and memory observations remain
  separate tests.

References: [buffer hardening](COMMUNICATION_BUFFER_HARDENING.md),
[acceptance matrix](PRODUCTION_ACCEPTANCE.md).

## 6. Security-enabled build-only configuration

- [ ] After PR 35 is merged, review the inactive configuration contract
  and resolve it against the pinned SDK in separate build directories.
  Review generated configurations, dependencies and unsafe overrides.
- [ ] Compile both board variants without flashing. Check signed application
  and bootloader sizes, partition offsets and packaging; use disposable keys
  and keep security-enabled artifacts out of ordinary release downloads.
- [ ] Review recovery and ROM download choices, key-block allocation,
  HMAC read-protection ordering and external signing custody. Do not enable
  anti-rollback security epochs or choose irreversible settings by default.
- [ ] Record actual build results and remaining physical requirements.
  Do not run flash or eFuse programming commands during software-only work.

References: [production security](PRODUCTION_SECURITY.md),
[ESP-IDF v5.5.5 security workflows](https://docs.espressif.com/projects/esp-idf/en/v5.5.5/esp32s3/security/security-features-enablement-workflows.html).

## 7. Comprehensive software verification

- [ ] Expand sanitized native regressions, independent crypto
  interoperability, malformed-input and fuzz testing, static analysis,
  state-machine and storage failure injection.
- [ ] Exercise cross-feature interactions, release manifest verification,
  recovery compatibility and both board profiles.
- [ ] Record the exact commit, dependencies, commands, fixture provenance,
  logs, artifact hashes and test results. Separate source review,
  simulation, host execution, cross-compilation and hardware execution.
- [ ] Review the cumulative diff and rerun CI on the merged baseline.
  Publish a clear remaining hardware test matrix rather than calling
  untested behavior verified.

## Next-session workflow and completion standard

Begin with phase 1, not a new general architecture rewrite. If phase 1 has
a physical validation dependency, record it and continue independent
software work in the other phases. Keep PRs small and update each against
the latest merged main before requesting review. Preserve previous changes
in shared test runners and CI files; recheck the resulting diff and CI.
Do not merge without authorization.

Each increment requires exact-version primary sources, repository inspection,
an implementation or explicitly identified design deliverable, reproducible
tests, actual results and documented limitations. A green check on an older
head is not evidence for the current revision. Avoid inventing test results,
hardware measurements or security properties. Keep legacy data compatibility
and recovery explicit. No real secrets or production signing keys in Git or CI.

## Physical validation — separate gate

After software work, validate on disposable Waveshare and LILYGO hardware:
eFuse inventory and authorized provisioning sequence; hardware HMAC;
Secure Boot/flash/NVS encryption enforcement; real interruption and rollback;
USB/radio behavior, heap, PSRAM, throughput and long transfers; and recovery
when an update or device fails. Record pre/post fuse state and per-trial
evidence as defined in the [acceptance matrix](PRODUCTION_ACCEPTANCE.md).
No physical test is marked passed by this roadmap. Do not program eFuses,
change live-device security settings or migrate valuable data merely because
software tests pass.
