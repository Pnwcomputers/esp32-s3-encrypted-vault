# Roadmap

Firmware, a desktop client and an Android app that turn an ESP32-S3 USB stick and a microSD card into an encrypted drive, for people who want to build their own from parts.

Last checked against the code: Dec 29, 2026. The next steps, in order, are in [TODO.md](TODO.md).

## Where it stands

**Works, with proof:**

- Both boards' firmware (Waveshare ESP32-S3-LCD-1.47 and LILYGO T-Dongle-S3) builds, and the Python and native host tests pass: [Vault checks](https://github.com/Pnwcomputers/esp32-s3-encrypted-vault/actions/workflows/ci.yml?query=branch%3Amain) on `main`, last run Dec 15, 2026 at commit `a2b318a`.
- On a Waveshare board: setup and unlock from a phone, file transfers from 0 to 64 KiB over USB serial, and the encrypted drive created and mounted in Windows. See [docs/VALIDATION.md](docs/VALIDATION.md) (Oct 19 and 29, 2026).
- On one T-Dongle-S3 with release 1.2.1: screen, LED, Wi-Fi page, unlock, and creating, writing, reading back, ejecting and replugging the drive. See [docs/T_DONGLE_S3.md](docs/T_DONGLE_S3.md) (Dec 13, 2026).
- The separate signed-update lab builds, and its host checks accept good signatures and refuse bad ones: the `ota-lab` job of the same run. See [docs/OTA_LAB.md](docs/OTA_LAB.md).

**Not proven yet:**

- Copies of many megabytes, copy speed seen by the computer, a full 256-file list and power loss in the middle of a write, on either board.
- Bluetooth unlock on a T-Dongle-S3, and browser flashing on either board.
- The firmware changes merged on Dec 15, 2026 (after release 1.2.1). They pass the host tests and build; no board test is recorded.
- Every row of the [production acceptance matrix](docs/PRODUCTION_ACCEPTANCE.md). All of them read NOT RUN.
- There has been no independent security review. Use disposable test data. Current limits are in [docs/THREAT_MODEL.md](docs/THREAT_MODEL.md).

## Milestones

### M1: Checks and documents you can trust

A green check means something was really checked, and no page describes the firmware as it was two releases ago.

- **Status:** in progress
- **Done when:** the link check fails on a broken link between files, the changelog lists every firmware change since 1.2.1, and a test keeps the protocol page in step with the firmware.

### M2: One release that covers both boards

Each release has the same full, checked package for the Waveshare board and for the T-Dongle-S3, and the flashing guide inside it states the right version.

- **Status:** in progress (the packager covers both boards; no release holds both packages yet)
- **Done when:** `tools/package_firmware.py` packages either board, a test covers both, and a published release holds both packages.

### M3: Tested on real boards

The open steps of the [hardware checklist](docs/HARDWARE_VALIDATION.md) have dated results, with speeds measured on the computer.

- **Status:** in progress
- **Done when:** every step in `docs/HARDWARE_VALIDATION.md` has a dated pass or fail for each board.

### M4: Signed updates without opening the case

The vault can take a signed update into a second slot and go back to the old version if the new one fails. The full plan is section 1 of the [security development roadmap](docs/ROADMAP_SECURITY_DEVELOPMENT.md).

- **Status:** in progress (a separate lab exists and CI builds the vault with two slots; the vault itself has no update path)
- **Done when:** a disposable board installs a signed update, refuses a changed one and rolls back, with the results recorded in rows B03 to B05 of the acceptance matrix.

### M5: Get your files back without the board

A desktop tool reads a vault card with the PIN or the recovery key, so a broken board doesn't mean waiting for a new one to reach your files. It is also the first step of the migration engine in section 4 of the [security development roadmap](docs/ROADMAP_SECURITY_DEVELOPMENT.md), which has to exist before any device-bound key.

- **Status:** in progress (`tools/extract_vault_files.py` reads the phone and desktop files, tested on cards written by the host tests; the USB drive is not covered, and the encrypted copy check in [docs/MIGRATION_PREFLIGHT.md](docs/MIGRATION_PREFLIGHT.md) compares bytes only)
- **Done when:** the tool extracts files and the USB drive from a card written by the firmware, and their SHA-256 hashes match the originals.

## Later

Ideas with no order yet. Nobody starts these until they move into a milestone.

Security (details and gates in [docs/ROADMAP_SECURITY_DEVELOPMENT.md](docs/ROADMAP_SECURITY_DEVELOPMENT.md)):

- Mix a secret held in the chip into the key, so a copied card can't be guessed offline (README roadmap; candidate design in [docs/DEVICE_KDF_V2_REFERENCE.md](docs/DEVICE_KDF_V2_REFERENCE.md))
- Stronger or upgradable key derivation, for example Argon2, with versioned on-card format migration (README roadmap)
- HTTPS or another authenticated channel for the web page (README roadmap)
- Secure Boot and flash encryption, only after review and with documented recovery (README roadmap)
- Anti-rollback counters and a defined nonce policy (README roadmap)
- FIDO or WebAuthn security keys (README roadmap)
- Less visible metadata: file counts, lengths and allocation patterns (README roadmap)
- Independent security review before any use with data that matters (README roadmap)

Reliability:

- Protection against power loss at any point of a write, with stress tests (README roadmap)
- Reset or recreate the USB volume from the web page, so a damaged header doesn't need a card reader (README roadmap; no such request exists in `vault_web.c` yet)
- Grow or reclaim USB drive capacity after old files are deleted (README roadmap)
- Idle-commit delay as a build option. The write cache size already is one (README roadmap)
- Tougher handling of overlapping Wi-Fi and USB work and of unplugging mid-transfer (README roadmap)
- Real dates on uploaded files. Nothing in the firmware sets the clock, so `vault_storage.c` stores the time since power-on (proposal)

Hardware and apps:

- Android manager app: control and manage the vault from the phone ([goals](docs/ROADMAP_BOARDS_AND_ANDROID.md#2-android-manager-app))
- Optional use of the T-Dongle-S3 button to lock or confirm pairing ([docs/ROADMAP_BOARDS_AND_ANDROID.md](docs/ROADMAP_BOARDS_AND_ANDROID.md))
