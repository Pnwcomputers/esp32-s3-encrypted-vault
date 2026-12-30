# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.0.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).
Dated sections before 1.0.0 record development history before the first release.

## [Unreleased]

### Added: read phone and desktop files from a card without the board
- `tools/extract_vault_files.py` lists and extracts the files stored through the
  web page or the desktop client, with the PIN or the recovery key. It only
  reads the card, asks for the PIN instead of taking it on the command line, and
  refuses changed or cut-off files. It doesn't read the encrypted USB drive.
  Tested on cards written by `vault_storage.c` in the host tests, not on a card
  from a real board. See [`docs/RECOVERY_KEY.md`](../docs/RECOVERY_KEY.md#offline-use).

### Firmware: a PIN of the wrong length gets the right message
- Changing the PIN to fewer than 6 or more than 63 bytes said "New PIN cannot
  be empty". It now names the allowed length, as first setup does.

### Firmware: requests with deeply nested JSON are refused
- The web server's requests are flat, so JSON with more than 8 levels is refused
  before it is parsed. Checked in the host tests, not on a board.

### Firmware: request data is cleared from memory after use
- The web server's JSON memory, the copy of the file list and a refused or
  incomplete request are erased before the memory is used for something else.
  The host test checks every block that is freed. Not tried on a board.

### Firmware: saved state is checked before anything starts (pull requests 29 and 32)
- **Damaged saved settings stop the start.** Firmware up to 1.2.1 erased the
  settings memory and carried on when it couldn't be read. The device now
  leaves it as it is and starts nothing: no screen, Wi-Fi, USB or SD card. The
  serial log names the error. A blank chip still starts normally.
- **Unlock attempts are counted first** (pull request 29). The attempt is saved
  before the PIN or recovery key is checked, and taken back when it was right.
  If the count can't be saved, unlocking is refused.
- **The retry record has a version** (pull request 32). A device with an older
  record keeps its count. An incomplete or unknown record stops the start. See
  [`docs/RETRY_STATE_VERSIONING.md`](../docs/RETRY_STATE_VERSIONING.md).

### Firmware: transfer buffers are erased after use (pull request 34)
- USB serial frames, file lists, file chunks and the browser session token are
  overwritten before their memory is released. See
  [`docs/COMMUNICATION_BUFFER_HARDENING.md`](../docs/COMMUNICATION_BUFFER_HARDENING.md).

These three pull requests change `firmware/main`. They pass the host tests and
both boards' builds. **No board test of them is recorded.**

### Security groundwork that doesn't change the vault firmware
- Pull request 30: a separate lab app that tests signed updates with two
  firmware slots, built by the new `ota-lab` CI job. See
  [`docs/OTA_LAB.md`](../docs/OTA_LAB.md).
- Pull request 31: a candidate design for a key tied to the device, with test
  vectors. No firmware uses it. See
  [`docs/DEVICE_KDF_V2_REFERENCE.md`](../docs/DEVICE_KDF_V2_REFERENCE.md).
- Pull request 33: `tools/verify_vault_snapshot.py` compares an encrypted copy
  of a card with the original and changes neither. See
  [`docs/MIGRATION_PREFLIGHT.md`](../docs/MIGRATION_PREFLIGHT.md).
- Pull request 35: an unused hardware security configuration, with
  `tools/check_security_config.py` to check it. See
  [`docs/HARDWARE_SECURITY_CONFIGURATION.md`](../docs/HARDWARE_SECURITY_CONFIGURATION.md).
- Pull request 36: the
  [security development roadmap](../docs/ROADMAP_SECURITY_DEVELOPMENT.md).

### Release package: the flashing guide states the right version
- `FLASHING.md` always said that CDC status reports 1.1. It now takes the number
  from the firmware version. A new test packages a made-up build, checks the
  guide and the checksums, and fails if `cdc_protocol.c` reports another major
  or minor version than `PROJECT_VER`.

### Release package: for the T-Dongle-S3 too
- `tools/package_firmware.py` needs `--board waveshare-s3-lcd-147` or
  `--board tdongle-s3`. It refuses a build made for the other board, and the
  flashing guide and `build-info.json` name the board. The ZIP has its own
  `.sha256` file. See [`docs/T_DONGLE_S3.md`](../docs/T_DONGLE_S3.md#release-files).

### Docs: the protocol page lists every diagnostics field
- `docs/PROTOCOL.md` was missing the read-ahead and free-memory fields. A test
  now compares the page with the firmware and names any field that differs. The
  README no longer states a test count, which went out of date.

### Docs: status pages match the firmware
- The FAQ and four pages in `docs/` no longer call the recovery key and the
  saved retry limit missing; both shipped in 1.2.0. The boards page says what
  has been tested on the T-Dongle-S3, and `CONTRIBUTING.md` asks for security
  reports by email, like the security policy.

### Docs: one roadmap and one to-do list
- `ROADMAP.md` and `TODO.md` in the repository root say what works, what is not
  proven yet and what comes next. The README's roadmap list moved there, and
  the older planning pages in `docs/` point to them. `lint` checks their layout.

### CI: the vault also builds with two firmware slots
- A new `two-slot` check builds both boards with
  `firmware/sdkconfig.defaults.two_slot`, the layout planned for updates that can
  go back. It checks that each application fits its slot and that the normal
  builds keep the released partition table and addresses. The images aren't
  published, and the normal release doesn't change. There is no update code yet.

### CI: the whole Android app is compiled
- A new `android` check runs `gradle :app:assembleDebug` with JDK 17, Gradle
  8.13 and SDK Platform 36.1 when a change touches `android/`. Until now only
  `PqUnlock.java` was compiled. The check is not required for merging and is
  not a phone test.

### CI: link check and issue labels do their job
- The link check stopped at one wrongly encoded character in
  `docs/VALIDATION.md` and still passed. The character is fixed, and the check
  now fails when a page links to a file that isn't in the repository. Links to
  websites are listed in the job summary and never fail it.
- The issue labeler asked for a version that doesn't exist, so it could not
  have started. It now uses 3.5 and looks at issue titles only.

### Docs: security policy matches the current release
- `.github/SECURITY.md` now asks for reports by email only, since GitHub
  private vulnerability reporting is not turned on for this repository.
- Supported versions changed from 1.0.x to 1.2.x, the latest release.
- Persistent retry limits are no longer listed as missing: the retry counter
  has been kept in NVS since 1.2.0, and the policy notes that reflashing or
  erasing the chip resets it.
- No response time is promised.

### CI: documentation-only pull requests skip the firmware build and tests
- A new `changes` job checks a pull request's files. When every changed file
  is Markdown or under `docs/` or `Logs/`, the `build` and `test` jobs are
  skipped, which GitHub reports as passing, so the required checks are met
  without waiting for both firmware images to compile. `lint` still runs.
- Pushes to `main` and `develop` always build and test, so every `main`
  commit still has firmware artifacts. If the `changes` job fails, `build`
  and `test` run as before.

### Docs: README checked against 1.2.1
- Python regression count is 25 (adds the USB-diagnostics capture checks).
- Background write commits and the second write cache are Waveshare-only;
  the T-Dongle-S3 commits inline. USB read-ahead listed as a feature with
  its window per board.
- Build defaults list the `-O2` speed-optimized build and QIO flash;
  `tools/usb_diagnostics.py` described as a capture tool; footer notes the
  first T-Dongle-S3 hardware checks. The T-Dongle-S3 roadmap item notes that
  releases from 1.2.1 already attach its merged image.

## [1.2.1] - 2026-12-13

### Fixed: USB drive on the LILYGO T-Dongle-S3 (no PSRAM)
First hardware test of the T-Dongle-S3 build (one unit, 2026-12-13). The 1.2.0
image booted, showed its screen, served the Wi-Fi portal and unlocked, but
**Enable SD card drive** failed for lack of internal RAM (`open_alloc_state`,
about 29 KB free). After the changes below the drive opens, mounts in Windows
in 10 to 30 seconds (30 GB volume, two connects), and writes, reads back and ejects cleanly.
- **File index takes only the memory it needs.** The phone/desktop file list
  was a fixed 40 KB table reserved at boot on every board. It is now allocated
  to fit the files present, grows as files are added, and is still erased on
  lock.
- **T-Dongle build frees internal RAM.** Fewer Wi-Fi buffers, and the Wi-Fi,
  FreeRTOS, ring-buffer, heap and screen-interrupt code runs from flash rather
  than RAM. Idle free internal RAM rose to about 147 KB.
- **Smaller SD staging buffer without PSRAM** (8 KiB instead of 32 KiB).
- **Write cache reserved when the drive is connected, largest piece first.**
  Without PSRAM the cache was requested at the first host write, by which time
  no unbroken 33 KB block was left, so every write failed (`cache_alloc`). The
  optional second cache for background commits is not allocated on this board.
- **Known limits on this board:** about 33 KB of internal RAM is free with the
  drive open for writing, read-ahead stays off in that state, and Bluetooth and
  long transfers are untested. The Waveshare build is unchanged apart from the
  file-index allocation.
- **Docs:** T-Dongle hardware status and measured memory in
  `docs/T_DONGLE_S3.md`; README notes the wait before Explorer shows the drive.

## [1.2.0] - 2026-12-13

### Docs: speed and stability recommendations
- **New `docs/PERFORMANCE.md`.** What limits speed (USB Full-Speed link, mount
  time, card and crypto), the recommended board, card and volume setup, how to
  move a volume made by older firmware from 4 KiB to 32 KiB clusters, and a
  reference measurement from a Waveshare board. Linked from the README.

### Firmware: USB drive could not be enabled (internal RAM), colorful status LED
- **Fixed: "USB drive could not be opened" on the Waveshare board.** With
  Wi-Fi, Bluetooth, LVGL, TinyUSB and the web server running, only about 6 KB
  of internal RAM was free, too little for the 4 KB stack of the drive-creation
  task, while the 8 MB PSRAM was almost unused. Wi-Fi/LwIP buffers and the
  Bluetooth host now allocate from PSRAM, LVGL uses the C heap instead of a
  fixed 64 KB internal pool, and allocations of 4 KB or more go to PSRAM
  (was 16 KB). About 72 KB of internal RAM now stays free with the drive
  mounted. The T-Dongle-S3 (no PSRAM) keeps LVGL's built-in pool. Delete an
  old `firmware/sdkconfig` to pick these up.
- **USB diagnostics name every refused drive open** (`stage=`), including
  three paths that recorded nothing before, and add `heap_int`,
  `heap_int_max` and `heap_psram` (free internal RAM, its largest free block,
  free PSRAM). `tools/usb_diagnostics.py` accepts the new stage names.
- **Status LED: more color, drive state and activity.** Power-on color sweep,
  hue drift while breathing, a rainbow spin on unlock, a color per USB drive
  state while unlocked, a disk-activity flicker on USB drive reads and writes,
  and a blue/white pattern during Bluetooth pairing. See
  [STATUS_LED.md](../docs/STATUS_LED.md).
- On-card format is unchanged.

### Firmware: faster USB drive reads and a speed-optimized build
- **USB read-ahead.** TinyUSB asks for the next 8 KiB of a READ only after
  the previous chunk has gone out over USB, so the SD read and decryption of
  every chunk used to leave USB idle in between. A sequential read now starts a
  `usb_drive_ahead` task that decrypts the following blocks into a window
  (128 KiB in PSRAM on the Waveshare board, 16 KiB on the T-Dongle-S3,
  `CONFIG_VAULT_DRIVE_PREFETCH_BLOCKS`) while the host is still receiving;
  the next callback only copies. Random access and any write stop it, and it
  runs only while both write caches are empty, so it never serves data older
  than a write. USB diagnostics add `ahead_kib`, `ahead_decrypted` and
  `ahead_hits`, and `tools/usb_diagnostics.py` captures them. A test now
  fails if the firmware reports a field the tool would silently drop.
- **Speed-optimized build.** `-O2` replaces ESP-IDF's debug `-Og` default
  (software GHASH, FatFs and the per-transfer copy loops all run in it), and
  flash runs in QIO instead of DIO. Both boards end up with about 5 KB more
  free internal RAM than before. Delete an old `firmware/sdkconfig` to pick
  these up.
- `-O2` exposed a `strncpy` truncation warning (an error under `-Werror`) in
  the upload catalog update; it now copies the bounded name explicitly.
- On-card format is unchanged.

### Docs: README brought up to date
- How to get flashable firmware for each board: the per-board CI download
  from the newest `main` build (Waveshare and T-Dongle-S3), or a release
  (Waveshare only, and only with features from before the last tag).
- Recovery key listed as a feature and in the docs table; the security limits
  no longer say credential recovery is missing.
- Write cache size per board (512 KB Waveshare, 16 KB T-Dongle-S3), the
  240 MHz default and a note to delete an old `firmware/sdkconfig`, the
  recovery-key and ML-KEM cross-checks in the test runner, and repository
  links and badges pointing at the repository's current name.

### Firmware: safer defaults and easier joining
- **No more shared Wi-Fi password.** Each vault makes its own random WPA2
  password on first boot: 16 characters such as `k7mq-x9rd-…`, about 79 bits,
  drawn while the RNG's internal entropy source is on. Devices upgraded from
  firmware that still had `53cur3ty` get a new one at the first boot. Every
  other setting is kept. The factory password can't be saved again.
- **Join from the screen.** While locked, the screen shows the network,
  password and address. The Waveshare board in portrait also shows a
  scan-to-join QR code (LVGL `LV_USE_QRCODE`). *Hide the Wi-Fi password on
  screen* in Device settings turns this off.
- **Retry limit survives power cycles.** The failure count is kept in NVS.
  The delay is 2, 4, 8, 16, 32 s, then 1, 2, 4, 8 and at most 15 minutes per
  attempt. A restart starts the current delay again. The web page now says
  how long to wait.
- **Bluetooth off by default.** A new *Bluetooth unlock* setting (off by
  default, and off after upgrading) starts the BLE service. When on, the
  vault advertises only while locked.
- Settings blob: two fields appended (`ble_enabled`, `lcd_hide_wifi`). Blobs
  from 1.1.x and from builds since then still load.
- Android: opens straight to the PIN for the last paired vault, and explains
  that Bluetooth unlock must be turned on in the web settings.
- Host tests: random-password format and uniform symbol use, factory-password
  replacement and refusal, settings migration of three blob layouts, the
  retry counter across a simulated restart, and the wait message.

### Firmware + Android: post-quantum Bluetooth unlock
- The Android unlock no longer sends the PIN as plain characteristic data,
  protected only by the Bluetooth link's P-256 key exchange. For each unlock
  the vault generates a fresh ML-KEM-768 key pair (NIST FIPS 203), and the
  app seals the mode and PIN with AES-256-GCM under an HKDF-SHA256 key from
  the ML-KEM shared secret. Reading a recorded unlock now requires breaking
  both ML-KEM-768 and P-256. Format and posture: docs/POST_QUANTUM.md.
- New characteristic `399c1003` (offer/read key, write sealed request in
  200-byte fragments; MTU 247). Result code 8 = sealed request rejected.
  The plaintext-PIN characteristic `399c1001` is compiled out unless
  `CONFIG_VAULT_BLE_LEGACY_PIN_UNLOCK` is set. Apps older than this update
  can no longer unlock, so update the app together with the firmware.
- ML-KEM from mlkem-native v2.1.0, vendored as `components/mlkem_native`
  (portable C, hardware RNG, keygen consistency test, heap temporaries). The
  BLE unlock worker stack is 12 KB (was 8 KB). Default ATT MTU 247 (was 128).
- Android 0.2: BouncyCastle `bcprov-jdk18on` 1.84 for ML-KEM. Android does not
  expose ML-KEM to apps.
- Host tests: RFC 5869 HKDF vectors, tamper and malformed-request cases, and
  byte-for-byte cross-checks of key generation, sealing and opening against
  OpenSSL's ML-KEM (pyca/cryptography ≥ 48, `tests/requirements.txt`). The
  app's Java sealing code is checked against the firmware. CI installs the
  test requirements. Spell check skips the vendored sources.

### Firmware: LILYGO T-Dongle-S3 (second board, untested on hardware)
- The firmware now builds for the LILYGO T-Dongle-S3 as well as the Waveshare
  ESP32-S3-LCD-1.47. A `VAULT_BOARD` Kconfig choice and `vault_board.h` hold
  each board's pins; `sdkconfig.defaults.tdongle_s3` selects the T-Dongle and
  turns PSRAM off. Plain `idf.py build` still builds the Waveshare board, with
  the same configuration as before.
- T-Dongle screen: new ST7735 driver (`vault_st7735.c`) with LILYGO's panel
  settings, landscape 160 x 80, an active-low backlight and a compact status
  layout. Status LED: APA102 on GPIO40/39 next to the Waveshare WS2812.
- Without PSRAM the USB drive's write cache is 4 blocks (16 KB) in internal
  RAM, set by `VAULT_DRIVE_CACHE_BLOCKS`. A pending write batch too big for
  that cache (left by a bigger board) is kept and reported as
  `journal_too_large` instead of a generic open failure.
- CI's `build` check builds both boards and uploads one download per board:
  `esp32-vault-waveshare-s3-lcd-147-<commit>` and `esp32-vault-tdongle-s3-<commit>`.
  Host tests add a 4-block cache run and a cross-cache journal check.
- `tools/build_wsl.sh --board tdongle-s3`. Docs: `docs/T_DONGLE_S3.md`.

### CI
- The checks are now named `build`, `test` and `lint`, the names main's branch
  rules require, so pull requests no longer show as blocked on checks that
  never ran. `lint` is new: Python syntax for `desktop`, `tests` and `tools`,
  `bash -n` on shell scripts, and `git diff --check` on the change (whitespace
  errors and leftover conflict markers).

### Firmware: recovery key
- Optional recovery key for a forgotten PIN: a random 128-bit secret shown once
  as 30 characters in six groups of five (Crockford base32 with a built-in typo
  check). Create, replace or remove it from the device page with the current
  PIN; Copy, Download .txt and Print are offered when it is shown.
- **Forgot your PIN?** on the lock screen unlocks with the recovery key and sets
  a new PIN in the same step. Typos are caught before the card is read and are
  not counted; a wrong key shares the PIN's retry delay.
- Stored as a separate `/vault/recovery.key` (AES-256-GCM wrap of the data key).
  `vault.meta`, the index and file contents are unchanged, so existing cards and
  older firmware are unaffected. Format: docs/RECOVERY_KEY.md.
- New endpoints: `GET /api/recovery`, `POST /api/recovery/create`,
  `POST /api/recovery/remove`, public `POST /api/recovery/unlock`.

### Firmware: drive speed
- Every SD transfer now goes through an internal DMA-capable staging buffer.
  The ESP32-S3 SD host can't DMA from PSRAM, where the drive's caches live, so
  ESP-IDF had been splitting each journal/segment write into one 512-byte
  command per sector. Journal and root writes are now sector-aligned staging
  chunks, and each run of consecutive records in a segment is one span.
- Sequential reads fetch up to seven consecutive encrypted records in one SD
  read (read-ahead) and decrypt whole blocks straight into the USB buffer.
- One AES-GCM context per drive session instead of re-keying every 4 KiB block.
- New segment files are preallocated to full size on first write, so they stay
  unfragmented and FAT fast-seek keeps working. Existing segments are unchanged.
- Unlock: PBKDF2-HMAC-SHA256 reuses the hashed HMAC pad states, halving SHA-256
  work per iteration. Output is identical (checked against OpenSSL); existing
  PINs, iteration count and vault files are unchanged.
- Unlock: PBKDF2 iterations now run on the SHA engine directly (the pattern
  ESP-IDF's own fast WPA2 key derivation uses): the pad midstates are written
  back to the engine before each one-block hash, instead of every hash taking
  the shared SHA/AES lock, enabling the peripheral clock and going through
  mbedTLS. The engine path is checked once per boot against the portable path
  and falls back to it on any mismatch, so it can only cost speed, never a
  wrong key. Output is unchanged; host tests check both paths against OpenSSL.
- `sdkconfig.defaults`: 240 MHz CPU (was the 160 MHz default) and an 8 KiB
  TinyUSB MSC buffer (was 4 KiB). Delete an existing `firmware/sdkconfig` (or set
  these in menuconfig) to pick them up.
- Background commits: when the 512 KiB write cache fills, it is handed to a
  separate `usb_drive_commit` task and a second cache takes new writes, so the
  host keeps writing while the previous batch is encrypted, journaled and
  applied. Before, the USB write that filled the cache waited for the whole
  commit, which is what made copies burst and then crawl. Reads see the newest
  data in either cache. A failed background commit drops both caches and the
  journal replays on the next open, as before. If the second cache can't be
  allocated, the drive falls back to the old inline commit.
- New volumes round the FAT up to a multiple of 4 sectors so the data area and
  every cluster start on a 4 KiB record boundary (each cluster used to straddle
  two records). The geometry is stored on the card, so existing volumes keep
  theirs and still open.
- Opening the drive logs the volume geometry: size, cluster size (and whether
  it is aligned), FAT size and segments written. A large FAT with 4 KiB
  clusters (volumes made before 1.1.0) is what makes Explorer take minutes to
  mount; only a new volume fixes that.
- USB diagnostics add device-side speed counters (`rd_kib`/`rd_ms`,
  `wr_kib`/`wr_ms`), commit timing split into encrypt, journal and apply,
  `waits`/`wait_ms` (time the host waited for a commit), `background`, and the
  volume geometry. Commits of 250 ms or more log `Slow commit` with the split.
  Boot logs `USB drive buffer N bytes`.
- Hardware throughput and mount timings for these changes have not been
  measured yet. The 1.1.0 baseline was about 471 KB/s read, 302 KB/s write.

### Firmware: write block
- New read-only (write-blocked) USB drive mode: tick **Read-only (write block)**
  on the drive card before enabling it, or make it the default in Device
  settings. The host sees a write-protected medium, and every WRITE is refused
  with DATA PROTECT before it reaches the cache. `POST /api/usb/connect` accepts
  `{"read_only": bool}`; `/api/status` adds `usb_drive_read_only`; settings add
  `usb_read_only`; USB diagnostics add `ro=`. Switching modes requires an eject.
- The settings blob gains a trailing field. Settings saved by 1.1.x load with
  the write block off. Downgrading to 1.1.x after saving settings resets them to
  factory defaults, including Wi-Fi.

### Compatibility and tests
- On-card drive format and journals are unchanged. A host test runs the frozen
  1.1.0 drive code and the current code against one card directory: current
  code replays a pending 1.1.0 journal, and 1.1.0 reads data written now.
- New host checks: background commit handoff, reads and partial writes against
  a committing batch, failure and journal replay, PBKDF2 vs OpenSSL, reusable GCM context, read-ahead
  invalidation and SD-read batching, minimum staging buffer, write block at the
  drive/MSC/web layers, and settings migration.
- `tools/verify_sd_encryption.py`: non-random records in segment files are now
  warnings, since preallocated never-written slots can hold old card data. The
  canary search remains the decisive check.

## [1.1.0] - 2026-10-29

### Firmware
- New virtual volumes >=4 GiB use 32 KiB FAT32 clusters. On one 64 GB device,
  recreating the virtual filesystem reduced the observed mount workload from
  about 124 seconds / 29,619 reads to 30 seconds / 3,761 reads, with zero device
  errors. Existing volumes keep their geometry; back up files before conversion.
- Add 16 KiB encrypted-drive file buffers and enable FAT fast-seek for read-only
  backing files. Periodic LCD updates release the shared USB gate before drawing.
- Add slow-transfer/flush logging and `02 GET_USB_DIAGNOSTICS`, plus
  `tools/usb_diagnostics.py`, to retain the first failed transfer and distinguish
  map/data I/O, authentication and cache-flush failures. Polling is not activity.
- Embed application version 1.1.0; CDC status reports 0x0101 (major/minor).
- When the microSD card can't be used, the LCD, web portal and unlock error now say
  why: exFAT or NTFS card ("reformat it as FAT32"), no readable FAT32 filesystem,
  card not detected, or vault folders not creatable. `/api/status` gains an
  `sd_error` field (`null` when the card is ready).
- USB drive writes are cached in PSRAM (128 × 4 KB) and committed in batches under
  a single `VLTTXN3` redo journal, after ~1 s idle, on SYNCHRONIZE CACHE, eject,
  lock, or when the cache fills. Previously every 4 KB write was journaled and
  fsynced on its own (~13 KB/s). **Eject before unplugging**: up to ~1 s of
  acknowledged writes can be lost otherwise. Older `VLTTXN2` journals still replay.
- Reads keep the current segment file open instead of reopening it per block.
- The SD bus runs at 40 MHz, falling back to 20 MHz if the card won't start.
- Unlocking no longer exposes an existing USB drive automatically; press
  **Enable/Reconnect SD card drive**.

### Documentation
- Preserve the updated README description, hardware links and cost estimates.
- Record the backup, restore hash checks, measured mount improvement and
  outstanding limits in `docs/VALIDATION.md`. exFAT remains deferred.

### Compatibility and validation
- The encrypted on-card format and settings remain compatible with 1.0.0;
  older single-block VLTTXN2 journals are still supported.
- The release targets the Waveshare ESP32-S3-LCD-1.47 USB stick, 16 MB flash
  and 8 MB octal PSRAM, using ESP-IDF 5.5.5.
- This remains development firmware. Mounting is faster, not instantaneous;
  read/write throughput remains limited by full-speed USB, encryption and
  journaling. The 128 GB device has not been hardware-tested in this update.

## [1.0.0] - 2026-10-21

First tagged release. Still a **development build for disposable test data**; see
the security limits in the README and `docs/THREAT_MODEL.md`.

### Firmware
- Binaries come from the image running on the validated board (ESP32-S3 rev 0.2,
  16 MB flash, 8 MB PSRAM): `esp32_vault`, compiled 2026-10-20 09:46 with ESP-IDF
  5.5.5. They were cut from a full flash backup that `esptool verify-flash` checked
  against the chip, and the app's embedded SHA-256 validates. The firmware source
  hasn't changed since commit `1bcc1f6` (PSRAM fix), which matches this build. Over
  USB CDC, `GET_STATUS` reports firmware version `0x0100`.
- Release assets: `bootloader.bin` (0x0), `partition-table.bin` (0x8000),
  `esp32_vault.bin` (0x10000) and `SHA256SUMS`. The settings (NVS) partition is not
  included, so a flashed board starts with factory defaults.

### Added
- `tools/verify_sd_encryption.py`: checks a card removed from the device. It plants
  a canary file through the vault, then searches the removed card (and optionally
  the raw device) for it, checks every vault record's ciphertext entropy, and flags
  files outside `/vault`. Procedure in `docs/VALIDATION.md`.

### Documentation
- README cleanup: removed duplicated intro/warning paragraphs and stray merge-leftover
  headings, added a documentation index and MIT license section, and corrected the
  subtitle (the Wi-Fi portal stays up while unlocked, so the device is offline but
  not air-gapped).
- Replaced template placeholders with project content: `docs/COMPATIBILITY.md`
  (renamed to fix a misspelled filename), `docs/TROUBLESHOOTING.md`, the
  bug report and hardware issue templates, and the code-of-conduct contact.
- Added `.github/SECURITY.md` and pointed the issue-template security link at it.
- Removed the unrelated "workstation deployment" issue template (left over from another
  project) and tailored the PR template and CONTRIBUTING to this repo's test and
  changelog workflow.
- Moved the original design spec (`NOTES.md`) to `docs/archive/ORIGINAL_SPEC.md`
  with a note that it describes superseded behavior (fixed PIN, Wi-Fi teardown).
- Folded `PATCH_NOTES.md` into this changelog.
- Refreshed stale statements in `docs/INSTALLATION.md` and
  `docs/HARDWARE_VALIDATION.md` to match the validation record.

### Fixed (repository)
- Moved the issue-labeler config from `.github/workflows/labeler.yml` (where GitHub
  tried to parse it as a workflow) to `.github/labeler.yml`, the path the
  auto-label workflow already referenced.
- Removed the duplicated front matter in the implementation-question issue template.

## 2026-10-20: Code review fixes and PSRAM (pre-release)

### Security
- Scrub the current and proposed credentials (and the raw request body) on **every**
  `change_pin` exit path, not only on success; also scrub the credential copy held in
  the parsed settings JSON before freeing it (`vault_web.c`). (Review L-1)
- Strengthened documentation of the hard-coded default Wi-Fi PSK: it is embedded in
  firmware and identical across un-reconfigured devices, so it provides no
  confidentiality until changed. No behavior change. (Review M-1; see
  `docs/THREAT_MODEL.md`, `docs/CODE_REVIEW.md`)

### Fixed
- **Enabled the board's 8 MB octal PSRAM** (`sdkconfig.defaults`) and allocate the USB
  drive's ~32 KB working set from it (`vault_drive.c`, runtime `heap_caps_calloc`, with
  an internal fallback; nothing static). Previously PSRAM was off, so the whole stack
  (Wi-Fi + LCD + USB + HTTP) competed for ~512 KB internal SRAM and the drive-state
  allocation failed under pressure, making **Enable SD card drive** always report
  "USB drive could not be opened." Confirmed fixed on hardware: the volume now mounts
  in Windows as a FAT32 drive ("ESP32 VAULT", ~57.8 GB). The drive capacity is still
  measured dynamically from the card's free space.
- CDC RX path now applies brief backpressure and logs an overflow instead of silently
  dropping received bytes when the worker falls behind (`cdc_protocol.c`). (Review L-4)
- `nvs_flash_init()` recovers from a blank/unformatted or version-changed NVS
  (erase-once-and-retry) instead of aborting the boot (`main.c`). (Review S-1)
- Desktop CLI reports malformed device responses cleanly instead of crashing with a
  traceback, and `ls` skips a single bad record instead of aborting the whole listing
  (`desktop/protocol.py`, `desktop/vault_cli.py`). (Review L-2)
- Desktop download verifies the device-returned `file_id` matches the requested file
  before writing, guarding against a firmware bug or session mix-up
  (`desktop/vault_client.py`). (Review L-3)

### Added
- `docs/CODE_REVIEW.md`: a full correctness + security review of the firmware and
  desktop tools (find → adversarial verify → synthesize), with findings and fixes.
- `LICENSE.md` (MIT).

## 2026-10-19: Encrypted USB drive and hardening

### Added
- Firmware split into modules (`vault_crypto`, `vault_storage`, `vault_web`,
  `vault_config`, `vault_runtime`, `cdc_protocol`, ...). AES-256-GCM chunk storage and
  encrypted catalog with a random data key wrapped by PBKDF2-HMAC-SHA256.
- First-use provisioning and PIN/passphrase unlock (replacing the fixed prototype
  PIN), browser session tokens, bounded RAM-only retry delays, NVS-backed settings,
  idle locking and credential rotation that preserves the data key. The SoftAP portal
  stays up while unlocked.
- Composite CDC + USB Mass Storage interface backed by AES-256-GCM encrypted data on
  the microSD, exposed only while unlocked and sized to nearly all free card capacity.
  Authenticated lazy block allocation, segmented backing files, a durable redo
  journal, FAT32 geometry, locked-medium gating, safe-eject handling and phone
  create/reconnect controls. See `docs/USB_DRIVE.md`.
- Non-blocking WS2812 RGB status LED controller for the onboard LED (GPIO38), wired to
  locked / PIN-entry / auth success+failure / unlocked / transfer / recovery states.
- Reproducible isolated WSL target build (`tools/build_wsl.sh`) with pinned ESP-IDF
  5.5.5, a regenerated component lockfile and exact component pins.
- Browser Host/Origin validation; storage usage hidden from unauthenticated status
  requests. Catalog/container trailing-byte checks and transfer ID validation.
- CI: Python, sanitized native host checks and an ESP32-S3 target build (replacing an
  unrelated Pester job). Python regressions expanded to 17 checks with a
  Windows-friendly `--python-only` mode; native browser-origin and trailing-catalog
  corruption checks added.

### Fixed
- First-time provisioning on ESP-IDF's accelerated AES-GCM path: provide non-null
  buffers for zero-byte catalog/file messages while keeping zero plaintext length.
  Added a strict driver-contract regression, and the web page now distinguishes
  setup/storage failures from incorrect credentials.
- TinyUSB 2.4.0 target-build error: removed the obsolete `rx_unread_buf_sz`
  initializer; CDC buffers are configured through sdkconfig defaults.
- CDC command-length checks, bounded TX backpressure waits, and shutdown now waits for
  the CDC worker before freeing its receive ringbuffer.
- NVS configuration is preserved on startup errors; display allocation is checked;
  the GUI no longer closes while a transfer worker is still running.

### Changed
- Hardened desktop client: partial serial writes, serialized command exchanges,
  monotonic timeouts, required acknowledgements, unique temporary downloads, fsync plus
  atomic replacement, and download cleanup. Ambiguous or unrelated ports require
  explicit selection.
- Filename downloads resolve to file IDs (including the ambiguous 14-byte legacy
  case); hex-ID downloads are retained. Path/control-character names are rejected.
  Existing destination and `.part` files are protected on failed downloads.
- Protocol documentation updated to describe the implemented wire format.

## 2026-10-13: Initial prototype

- Single-file prototype (`main.c`): ST7789 LCD via LVGL 9 (34-px column gap, full
  refresh), SDMMC microSD mount, a `MyEarPods` SoftAP with a fixed-PIN unlock page, and
  TinyUSB CDC after unlock. Superseded by the 2026-10-19 rework.
- Original design notes (now `docs/archive/ORIGINAL_SPEC.md`), desktop protocol
  skeleton and initial docs.
