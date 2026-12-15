<p align="center">
  <img src="assets/esp32vaultlogo.jpg" alt="Self-Hosted, Offline Encrypted USB Storage for the ESP32-S3." width="600"/>
</p>

# 🔐 ESP32-S3 Encrypted Vault Drive *via MicroSD Card*
## *Self-Hosted, Offline Encrypted USB Storage Using An ESP32-S3*

![Platform](https://img.shields.io/badge/Platform-ESP32--S3-E7352C)
![Framework](https://img.shields.io/badge/ESP--IDF-5.5.5-blue)
![UI](https://img.shields.io/badge/LVGL-9-blueviolet)
![Encryption](https://img.shields.io/badge/Encryption-AES--256--GCM-green)
![KDF](https://img.shields.io/badge/KDF-PBKDF2--HMAC--SHA256-green)
![Status](https://img.shields.io/badge/Status-Development%20Build-orange)
![GitHub issues](https://img.shields.io/github/issues/Pnwcomputers/esp32-s3-encrypted-vault)
![Maintenance](https://img.shields.io/badge/Maintained-Yes-green)
![License](https://img.shields.io/badge/License-MIT-yellow)
![Release](https://img.shields.io/github/v/release/Pnwcomputers/esp32-s3-encrypted-vault)

### **A ~$100 +/- Encrypted USB Drive You Build Yourself: Using an ESP32-S3 and a microSD Card, Unlocked From a Local Web Portal!!**

Hardware-encrypted flash drives typically cost **$150–$250 for just 64 GB**. This project does the same basic job with about **~$100 +/- in parts**: a ~$25 ESP32-S3 USB stick and an ordinary microSD card of your choice. 
Need more space? 
Swap in a bigger card. 
The firmware is open source (MIT), so you can read exactly how your data is protected.

Development firmware for the [**Waveshare ESP32-S3-LCD-1.47**](https://a.co/d/0b47s5Qs) (specifically the USB-A thumb-drive form factor) that turns a plain microSD card into an encrypted vault. The card holds only AES-256-GCM ciphertext. The device hosts its own Wi-Fi access point and web portal; after you unlock there, the ESP32 exposes the decrypted volume to the host computer as a real USB drive, decrypting and encrypting every block on the fly. No router, no internet, no buttons, no touch input. The same firmware also builds for the [**LILYGO T-Dongle-S3**](docs/T_DONGLE_S3.md) USB stick.

<p align="center">
  <img src="assets/vault-unlocked.webp" alt="ESP32-S3 Encrypted Vault Drive prototype connected over USB, with the LCD showing VAULT UNLOCKED and free storage" width="700"/>
</p>
<p align="center"><em>Flashed T-Dongle S3 in its unlocked state, showing available storage and the illuminated enclosure.</em></p>

> ⚠️ **This is a development build for disposable test data.** The ESP-IDF 5.5.5 target build is clean, the host regression suite passes, and the encrypted USB drive has been verified creating, mounting (FAT32), reading and writing on real Windows. Device-bound keys, authenticated transport, Secure Boot/flash encryption and an independent security review are **not** done; see [Security Model & Limits](#️-security-model--limits).

> 🐢 **Intended use: small files.** The vault is meant for small files such as text documents, notes, configs and keys, not large media, disk images or backups. The ESP32-S3 has only a [USB 2.0 Full-Speed](https://documentation.espressif.com/esp32-s3_datasheet_en.pdf) interface (12 Mbit/s, so at most about 1.5 MB/s before USB protocol overhead), and every block is also encrypted or decrypted and written to or read from the microSD card on the fly. Expect real transfers to be well below 1.5 MB/s. On the Waveshare board the device itself reads and decrypts at about 12 MB/s, so the USB link is the limit; the copy rate seen by the computer has not been timed yet. See [setup recommendations for best speed and stability](docs/PERFORMANCE.md).

---

## 💡 Why This Exists

Commercial encrypted USB drives work well, but they're expensive, their capacity is fixed when you buy them, and their firmware is closed. The goal here is an **inexpensive, open alternative** made from parts anyone can buy.

| | **This project** | Typical hardware-encrypted flash drive |
|---|---|---|
| **Cost Estimate(s)** | **$25** ESP32-S3 device + FAT32 capable microSD Card | $150 - $250 +/- |
| **Bigger capacity** | Buy a bigger microSD card | Buy a new, pricier drive |
| **Encryption** | AES-256-GCM, done on the ESP32 | AES-256 (usually XTS), done in the drive |
| **Unlock** | Phone/browser over the device's own Wi-Fi | Physical keypad on the drive |
| **Firmware** | Open source (MIT) and auditable | Closed |
| **Certification & tamper resistance** | [Prototype roadmap](docs/CERTIFICATION_AND_TAMPER_RESISTANCE.md) | Varies by model and validated configuration |

<sub>Typical 64 GB street prices as of Oct 2026 for drives such as the Apricorn Aegis Secure Key 3NX, Kingston IronKey Keypad 200 and iStorage datAshur PRO2; prices vary by retailer. Board price from Waveshare's store.</sub>

Use disposable test data with the prototype. Compare commercial models using their exact certificates and published security policies.

---

## 📌 Project Status

| Area | State |
|------|-------|
| ESP-IDF 5.5.5 target build & link | ✅ Clean (no warnings) |
| Host regression suite (ASan/UBSan) | ✅ 25 Python + native firmware + encrypted-drive checks pass, plus recovery-key and ML-KEM cross-checks against independent references |
| Phone/web setup, unlock, credential rotation | ✅ Verified on hardware |
| Encrypted USB-serial (CDC) file round-trips | ✅ Verified on hardware (0 B … 64 KiB, SHA-256 match) |
| **Encrypted USB drive (MSC) on Windows** | ✅ Create + mount (FAT32) + read/write/delete verified |
| Flashable firmware for both boards from CI | ✅ Built on every push and pull request |
| LILYGO T-Dongle-S3 | ✅ Screen, LED, Wi-Fi portal, unlock and encrypted USB drive (create, mount, write, read back, eject) verified on one unit, 2026-12-13, from release 1.2.1 on (1.2.0 cannot enable the drive on this board); files also survived an unplug and replug; ⏳ transfers of many megabytes not yet measured; Bluetooth not tested (not in use on this unit) |
| On-device durability: eject/remount, power-cycle, long transfers, max catalog | ✅ But needs further exercise |
| Device-bound keys, HTTPS, Secure Boot, signed updates, security review | ❌ Deferred (see Roadmap) |

<details>
<summary>🐛 Recently fixed</summary>

| # | Area | Issue | Fix |
|---|------|-------|-----|
| 1 | `sdkconfig.defaults`, `vault_drive.c` | 8 MB PSRAM was disabled, so the whole stack (Wi-Fi + LVGL + TinyUSB + HTTP) competed for ~512 KB internal SRAM and the USB drive's ~32 KB working allocation failed; **Enable SD card drive** always reported *"USB drive could not be opened."* | Enabled octal PSRAM and allocate the drive state from it at runtime (internal fallback; nothing static). Drive now mounts in Windows as a 57.8 GB FAT32 volume. |
| 2 | `vault_web.c` (L-1) | Current & new credentials left un-zeroed on `change_pin` error paths. | Scrub credentials and request body on **every** exit path. |
| 3 | `cdc_protocol.c` (L-4) | Unchecked `xRingbufferSend` could silently drop received bytes under backpressure. | Apply brief backpressure and log overflow instead of a silent drop. |
| 4 | `main.c` (S-1) | `nvs_flash_init()` aborted boot on a blank/version-changed NVS. | Earlier development builds erased once and retried; startup now preserves NVS on errors and stops before enabling services. |
| 5 | `desktop/` (L-2, L-3) | CLI crashed on malformed device responses; download didn't bind the returned `file_id` to the request. | Graceful error handling + skip bad `ls` records; verify the device returned the requested file. |
| 6 | `sdkconfig.defaults` | With Wi-Fi, LVGL, TinyUSB and the web server running, only about 6 KB of internal RAM was free on the Waveshare board, too little for the drive-creation task; **Enable SD card drive** could fail with *"USB drive could not be opened."* | Wi-Fi/LwIP buffers, the Bluetooth host, LVGL and allocations of 4 KB or more now use PSRAM. About 72 KB of internal RAM stays free with the drive mounted. |
| 7 | `vault_storage.c`, `vault_drive.c`, `sdkconfig.defaults.tdongle_s3` | On the T-Dongle-S3 (no PSRAM) the encrypted USB drive could not be opened for lack of internal RAM, and once it opened every write failed because no unbroken 33 KB block was left for the write cache. | The file index is allocated to fit instead of a fixed 40 KB table, the T-Dongle build moves Wi-Fi/FreeRTOS code out of RAM and uses fewer Wi-Fi buffers, and the write cache is reserved when the drive is connected, largest piece first. Released in 1.2.1. |

A full multi-dimension code + security review is in [`docs/CODE_REVIEW.md`](docs/CODE_REVIEW.md).

</details>

---

## ✨ Key Features

- **🔐 Encrypted at rest**; AES-256-GCM protects every file chunk and the catalog; a random data key is wrapped with PBKDF2-HMAC-SHA256. A removed card is just ciphertext.
- **📶 Self-hosted unlock**; The device runs its own WPA2 SoftAP and embedded web portal at `http://192.168.4.1`. No router or internet required; app assets are baked into firmware.
- **💾 Real encrypted USB drive**; While unlocked, the microSD is exposed to the host as a FAT32 USB Mass Storage drive ("ESP32 VAULT"). The ESP32 decrypts on read and encrypts on write, block by block; the host never sees raw card sectors.
- **🛡️ Read-only write block**; Connect the drive write-protected so the computer can open and copy files but can't add, change or delete anything. Choose it per connection or as the default.
- **🔌 USB CDC file protocol + desktop tools**; A second interface offers a framed, CRC-checked file-transfer protocol with a Python CLI and GUI.
- **🖥️ LCD status + RGB LED**; ST7789 1.47″ LCD status screen (LVGL 9) and a GPIO38 WS2812 status LED (normal / dim / off) that shows lock state, USB drive state, drive activity and Bluetooth pairing ([patterns](docs/STATUS_LED.md)).
- **🔒 Lock discipline**; Idle auto-lock, lock-on-eject, and credential rotation that rewraps the data key **without** rewriting file contents. Session keys are zeroed on lock.
- **🧱 Journaled writes**; Host writes are cached in RAM (up to 512 KB / ~1 s on the Waveshare board, 16 KB on the T-Dongle-S3, which has no PSRAM) and committed in batches through an authenticated redo journal (then segments, maps and root) with `fsync`, plus `.tmp`/`.bak` atomic replacement. On the Waveshare board a full cache is committed in the background while a second cache takes new writes; the T-Dongle-S3 commits inline. **Eject before unplugging**, or the last cached writes can be lost.
- **📖 USB read-ahead**; Sequential reads are decrypted ahead into a window (128 KB in PSRAM on the Waveshare board, 16 KB on the T-Dongle-S3, used only while enough internal RAM is free) while the previous chunk is still going out over USB.
- **🧪 Verifiable**; Host regression suite under AddressSanitizer/UBSan and a reproducible, isolated WSL target build.
- **⚛️ Post-quantum Bluetooth unlock**; The Android app seals the PIN with a fresh ML-KEM-768 (NIST FIPS 203) key pair per unlock and AES-256-GCM, inside the paired Bluetooth link. A recorded unlock stays safe unless both ML-KEM and P-256 fall. Data at rest is AES-256, which is already quantum-resistant. See [`docs/POST_QUANTUM.md`](docs/POST_QUANTUM.md).
- **🗝️ Recovery key**; An optional 30-character recovery key unlocks the card and sets a new PIN if the PIN is forgotten. Create, replace or remove it from the device page. See [`docs/RECOVERY_KEY.md`](docs/RECOVERY_KEY.md).
- **🔑 Per-device Wi-Fi password**; Random on first boot (no shared factory password), shown with a scan-to-join QR code while locked.
- **🚦 Persistent retry limit**; Failed PIN attempts survive power cycles and the wait grows up to 15 minutes, so unplugging doesn't reset guessing.
- **🚫 No buttons or touch**; Everything is driven over Wi-Fi, Bluetooth and USB.

## 🧩 How It Works

1. **Boot / pairing**; The device initializes the LCD, mounts the FAT32 microSD (never auto-formatting on failure), and brings up the `MyEarPods` SoftAP + web portal.
2. **Authenticate**; You connect to the AP and open `http://192.168.4.1`. First use creates a PIN/passphrase (6–63 UTF-8 bytes); later boots ask for it. Unlock derives the key that unwraps the random data key.
3. **Access**; Once unlocked, the vault is globally unlocked: press **Enable SD card drive** and the host sees the decrypted FAT32 volume. A browser session token (held only in the page) gates further web actions.
4. **Lock**; Safely eject in Windows, then lock (or let idle auto-lock fire). Keys and caches are wiped; the USB medium disappears.

## 🔌 Hardware & Pinout

Target: **Waveshare ESP32-S3-LCD-1.47** (no touch), 16 MB flash, 8 MB embedded octal PSRAM. **Confirm your exact board revision and schematic before flashing; do not apply these pins to another similarly named model.**

| Interface | Signal | GPIO |
|-----------|--------|------|
| **ST7789 LCD** | MOSI / SCLK / CS / DC / RST / BL | 45 / 40 / 42 / 41 / 39 / 48 |
| **microSD (SDMMC 4-bit)** | CLK / CMD / D0 / D1 / D2 / D3 | 14 / 15 / 16 / 18 / 17 / 21 |
| **RGB status LED (WS2812)** | DIN | 38 |

**Second board (first hardware checks passed, see its notes): LILYGO T-Dongle-S3**, 16 MB flash, no PSRAM, ST7735 160 x 80 screen, APA102 LED. Build it with the `sdkconfig.defaults.tdongle_s3` overlay; pins, flashing, first-boot checks and its limits are in [`docs/T_DONGLE_S3.md`](docs/T_DONGLE_S3.md).

## 🚀 Getting Started

### Prerequisites

- 💻 [Waveshare ESP32-S3-LCD-1.47 USB-A Board](https://a.co/d/0372fDFW) (16 MB flash, 8 MB PSRAM), or a LILYGO T-Dongle-S3 (original 0.96″ screen model; [first hardware checks passed, see its notes](docs/T_DONGLE_S3.md))
- 💾 A [microSD card](https://a.co/d/02GP0tbx) (Start with disposable test data ONLY)
- 🧰 [ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/get-started/index.html) **5.5.5** (the manifest pins the verified framework and component versions)
- 🔌 USB-A connection + Host Computer
- 🧱 *Optional but Recommended* [3D Printed Enclosure](https://makerworld.com/models/3516763?appSharePlatform=copy)

### Use the Device

1. **💾 Insert a FAT32 microSD and power the device over USB.** Failed SD mounts never auto-format the card.
2. **📶 Connect to `MyEarPods`.** Each vault makes its own random Wi-Fi password on first boot and shows it on the screen while locked. On the Waveshare board, scan the QR code to join. You can hide it from the screen in Device settings once you have saved it.
3. **🔓 Open `http://192.168.4.1`.** On first use, create and confirm a PIN or passphrase (6–63 UTF-8 bytes). On later boots, enter the existing credential.
4. **🟢 Press "Enable SD card drive"** once, then use **ESP32 VAULT** in File Explorer. Tick **Read-only (write block)** first if the computer should only read it. It uses nearly all currently free microSD capacity; user files are never stored in ESP32 flash. **Safely eject in Windows before locking**; automatic locking waits while the drive is connected. See [USB drive behavior & limits](docs/USB_DRIVE.md).
5. **⚙️ Open Device settings** to change Wi-Fi name/password/channel, hidden SSID, idle lock, USB access, Bluetooth unlock (off by default), showing the Wi-Fi password on screen, LED mode, screen brightness and rotation. Enter the current credential to save, then **Restart** from the page to apply network/USB/display changes.
6. **🔑 Change the PIN/passphrase** separately using the old credential plus confirmation. This rewraps the data key without rewriting file contents.
7. **🗝️ Create a recovery key** under **Recovery key** on the same page and keep it away from the device. If the PIN is forgotten, **Forgot your PIN?** on the lock screen unlocks with it and sets a new PIN. Details in [`docs/RECOVERY_KEY.md`](docs/RECOVERY_KEY.md).

### Flash Prebuilt Firmware (no toolchain needed)

Each image runs on one board only, so pick the download for yours:

| Board | CI download (current `main`) | GitHub release |
|-------|------------------------------|----------------|
| Waveshare ESP32-S3-LCD-1.47 | `esp32-vault-waveshare-s3-lcd-147-<commit>` | ✅ |
| LILYGO T-Dongle-S3 | `esp32-vault-tdongle-s3-<commit>` | ✅ from 1.2.1: one merged image, `esp32-vault-tdongle-s3-v<version>-merged.bin` |

> ⏱️ **The drive takes a while to appear the first time.** After you press **Enable SD card drive**, Windows reads the drive's file table over the USB Full-Speed link (about 1 MB/s) before Explorer shows it. Measured: 10 to 30 seconds for a new 30 GB drive on the T-Dongle-S3 (two connects). A drive created by older firmware (4 KiB clusters) has a much larger file table and takes longer. This happens at every connect, not only the first; see [`docs/PERFORMANCE.md`](docs/PERFORMANCE.md).

**Browser-based flashing (no Python or ESP-IDF required).** Use [Spacehuhn ESP Web Tool](https://esptool.spacehuhn.com/), [Espressif ESP Tool](https://espressif.github.io/esptool-js/) or [Adafruit WebSerial ESPTool](https://adafruit.github.io/Adafruit_WebSerial_ESPTool/) in desktop Chrome or Edge. Choose the [Waveshare ESP32-S3-LCD-1.47 quick start](docs/WEB_FLASHING.md#quick-start-waveshare-esp32-s3-lcd-147) or the [LILYGO T-Dongle-S3 quick start](docs/WEB_FLASHING.md#quick-start-lilygo-t-dongle-s3). The [full web flashing guide](docs/WEB_FLASHING.md) covers checksums, BOOT mode, flash offsets and safe updates. A merged image goes at `0x0` and resets settings; a compatible application-only update goes at `0x10000` without erase-all. Browser flashing on these physical boards is not yet verified.

**Command-line flashing.** Put the board in download mode first (hold **BOOT** while plugging it in), and install esptool with `pip install esptool`.

**From CI (newest code, both boards).** Successful CI firmware builds of `main` produce a download per board. Open the [Actions tab](https://github.com/Pnwcomputers/esp32-s3-encrypted-vault/actions/workflows/ci.yml?query=branch%3Amain), pick the newest successful **Vault checks** run, and download your board's file under **Artifacts** (you need to be signed in to GitHub). Unzip it, check it with `sha256sum -c SHA256SUMS`, then flash the whole image:

```sh
esptool --chip esp32s3 --port YOUR_PORT write-flash 0x0 merged-binary.bin
```

The merged image clears the NVS settings region even without erase-all. For a compatible application-only update that normally preserves settings, write only the matching board's application: `esptool --chip esp32s3 --port YOUR_PORT write-flash 0x10000 esp32_vault.bin`. Each download also has `BOARD.txt` and the `sdkconfig.built` it was made from.

**From a release, Waveshare board.** Download the assets from the [latest release](https://github.com/Pnwcomputers/esp32-s3-encrypted-vault/releases/latest), check them with `sha256sum -c SHA256SUMS`, then:

```sh
esptool --chip esp32s3 --port YOUR_PORT write-flash \
  --flash-mode dio --flash-size 16MB --flash-freq 80m \
  0x0 bootloader.bin 0x8000 partition-table.bin 0x10000 esp32_vault.bin
```

**From a release, T-Dongle-S3 (1.2.1 or later).** Download `esp32-vault-tdongle-s3-v<version>-merged.bin` and its `.sha256` file from the same release page, compare the checksum (`sha256sum -c esp32-vault-tdongle-s3-v<version>-merged.bin.sha256`, or `Get-FileHash` on Windows), then write the single image. This also clears saved settings:

```sh
esptool --chip esp32s3 --port YOUR_PORT write-flash 0x0 esp32-vault-tdongle-s3-v<version>-merged.bin
```

Do not use 1.2.0 on the T-Dongle-S3: it cannot enable the encrypted USB drive there.

Releases are tagged less often than `main` changes. Release 1.2.0 added the recovery key, post-quantum Bluetooth unlock, per-device Wi-Fi password, USB read-ahead and T-Dongle-S3 support in the source; 1.2.1 makes the encrypted USB drive work on the T-Dongle-S3. Anything listed under **Unreleased** in the [changelog](Logs/CHANGELOG.md) is only in CI downloads and local builds until the next release.

Unplug and replug without BOOT to start the firmware. A merged install clears NVS and initializes new Wi-Fi settings, including a random password. The Waveshare three-file release install normally leaves NVS intact; compatible application-only updates also normally preserve settings. Follow the release's included `FLASHING.md` or CI `flash_args` if they differ. Normal firmware flashing targets internal ESP flash, not the microSD card; safely eject, back up the card and use disposable test data. If you update the firmware, update the Android app too: older app versions can't use the new Bluetooth unlock.

### Build & Flash

From an ESP-IDF 5.5.5 terminal:

```sh
cd firmware
idf.py set-target esp32s3
idf.py build
idf.py -p YOUR_PORT flash monitor
```

The defaults select the Waveshare board, 16 MB flash, the custom partition table, long FAT filenames, USB CDC + MSC, a 240 MHz CPU, a speed-optimized (`-O2`) build, QIO flash and the board's octal PSRAM. The committed lockfile pins `esp_tinyusb`, `esp_lvgl_port`, LVGL 9 and `led_strip`. If you built before, delete `firmware/sdkconfig` so changed defaults are picked up.

**Isolated / reproducible build (no system ESP-IDF needed):**

```sh
bash tools/build_wsl.sh            # downloads pinned ESP-IDF + compiler to /var/tmp on first run
bash tools/build_wsl.sh --clean-config   # verify the committed sdkconfig defaults
```

Outputs are copied to `artifacts/firmware/` (`artifacts/firmware-tdongle-s3/` for the T-Dongle-S3). This helper builds **without** flashing.

**LILYGO T-Dongle-S3:** add the board overlay and use its own build directory (or `bash tools/build_wsl.sh --board tdongle-s3`):

```sh
idf.py -B build-tdongle-s3 -D SDKCONFIG=build-tdongle-s3/sdkconfig \
  -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.tdongle_s3" build
```

### Desktop Tools (USB CDC)

From the repository root, install `desktop/requirements.txt`, then:

```sh
python -m desktop.vault_cli ports
python -m desktop.vault_cli status
python -m desktop.vault_cli ls
python -m desktop.vault_cli upload test.txt
python -m desktop.vault_cli download test.txt
python -m desktop.vault_cli lock
python -m desktop.vault_gui
```

Unlock through Wi-Fi before USB file operations. The CDC path is a **file-transfer protocol**, not a drive letter (that's the MSC drive above). It supports up to 256 records, 127 UTF-8 bytes per filename, and 4 GiB − 1 byte per file; practical transfers are smaller.

## 🧪 Verification

```sh
python tests/run_checks.py
# Windows without GCC/OpenSSL (desktop checks only):
python tests/run_checks.py --python-only
```

The runner executes 25 Python regression functions (protocol, client and USB-diagnostics capture) plus C regression executables built from the actual firmware web/config/runtime/storage/recovery/drive code, and checks the recovery-key format and the post-quantum Bluetooth unlock against independent Python references. Install `tests/requirements.txt` for those cross-checks (they are skipped without it); with a JDK installed it also checks the Android app's unlock sealing against the firmware. The Linux host harness needs GCC, OpenSSL dev headers and libcjson; it substitutes host crypto/HTTP/NVS/FreeRTOS adapters (it does **not** exercise mbedTLS or ESP32 drivers). AddressSanitizer and UndefinedBehaviorSanitizer are enabled. In restricted environments where LeakSanitizer can't read `/proc`, run `ASAN_OPTIONS=detect_leaks=0 python tests/run_checks.py`.

To confirm a removed card holds only ciphertext, use `tools/verify_sd_encryption.py`. It plants a canary file through the vault, then scans the removed card for it. See [Verify the card is encrypted](docs/VALIDATION.md#verify-the-card-is-encrypted).

See [validation results](docs/VALIDATION.md) and the [remaining hardware checks](docs/HARDWARE_VALIDATION.md).

## 📚 Documentation

| Topic | Document |
|-------|----------|
| Installation & build | [`docs/INSTALLATION.md`](docs/INSTALLATION.md) |
| Browser-based firmware flashing | [`docs/WEB_FLASHING.md`](docs/WEB_FLASHING.md) |
| Device settings & HTTP API | [`docs/CONFIGURATION.md`](docs/CONFIGURATION.md) |
| Encrypted USB drive | [`docs/USB_DRIVE.md`](docs/USB_DRIVE.md) |
| Best speed & stability: setup recommendations | [`docs/PERFORMANCE.md`](docs/PERFORMANCE.md) |
| Certification & tamper resistance | [Roadmap](docs/CERTIFICATION_AND_TAMPER_RESISTANCE.md) |
| Production boot, update and recovery design | [Production security](docs/PRODUCTION_SECURITY.md) |
| Reversible signed OTA laboratory | [OTA lab](docs/OTA_LAB.md) |
| Security development continuation | [Implementation roadmap](docs/ROADMAP_SECURITY_DEVELOPMENT.md) |
| Device key binding and media migration | [Design proposal](docs/DEVICE_KEY_MIGRATION.md) |
| Production access and acceptance tests | [Hardware evidence plan](docs/PRODUCTION_ACCEPTANCE.md) |
| More boards & Android manager app | [Roadmap](docs/ROADMAP_BOARDS_AND_ANDROID.md) |
| Android Bluetooth unlock | [Android app](android/README.md) |
| Post-quantum posture & BLE unlock format | [`docs/POST_QUANTUM.md`](docs/POST_QUANTUM.md) |
| USB CDC wire protocol | [`docs/PROTOCOL.md`](docs/PROTOCOL.md) |
| Status LED patterns | [`docs/STATUS_LED.md`](docs/STATUS_LED.md) |
| LILYGO T-Dongle-S3 board | [`docs/T_DONGLE_S3.md`](docs/T_DONGLE_S3.md) |
| Setup & recovery | [`docs/PROVISIONING_AND_RECOVERY.md`](docs/PROVISIONING_AND_RECOVERY.md) |
| Recovery key | [`docs/RECOVERY_KEY.md`](docs/RECOVERY_KEY.md) |
| Security model & limits | [`docs/THREAT_MODEL.md`](docs/THREAT_MODEL.md) |
| Proposed key design (future) | [`docs/KEY_DESIGN.md`](docs/KEY_DESIGN.md) |
| Code & security review | [`docs/CODE_REVIEW.md`](docs/CODE_REVIEW.md) |
| Validation evidence | [`docs/VALIDATION.md`](docs/VALIDATION.md) |
| Hardware validation checklist | [`docs/HARDWARE_VALIDATION.md`](docs/HARDWARE_VALIDATION.md) |
| Compatibility | [`docs/COMPATIBILITY.md`](docs/COMPATIBILITY.md) |
| Troubleshooting | [`docs/TROUBLESHOOTING.md`](docs/TROUBLESHOOTING.md) |
| FAQ | [`FAQ.md`](FAQ.md) |
| Changelog | [`Logs/CHANGELOG.md`](Logs/CHANGELOG.md) |

## 🗂️ Project Structure

```text
esp32-s3-encrypted-vault/
├── firmware/
│   ├── main/
│   │   ├── main.c                 # Boot, LCD/LVGL, SoftAP, task wiring
│   │   ├── vault_crypto.*         # AES-256-GCM + PBKDF2 wrappers
│   │   ├── vault_pq.*             # Post-quantum sealed unlock (ML-KEM-768 + HKDF + GCM)
│   │   ├── vault_ble.*            # Bluetooth unlock service
│   │   ├── vault_storage.*        # Catalog/index, key wrap, file chunks
│   │   ├── vault_recovery.*       # Recovery key (format, wrap, unlock)
│   │   ├── vault_drive.*          # Encrypted USB block device + redo journal
│   │   ├── vault_msc.*            # TinyUSB Mass Storage callbacks
│   │   ├── vault_web.*            # HTTP portal + REST API
│   │   ├── vault_index.html       # Embedded web UI
│   │   ├── cdc_protocol.*         # USB CDC file-transfer protocol
│   │   ├── vault_config.*         # NVS-backed settings
│   │   ├── vault_runtime.*        # Serialization gate + idle lock
│   │   ├── vault_board.h          # Per-board pins (Waveshare / T-Dongle-S3)
│   │   ├── vault_st7735.*         # T-Dongle-S3 screen driver
│   │   └── status_led.*           # WS2812 or APA102 status LED
│   ├── components/mlkem_native/   # Vendored mlkem-native (ML-KEM-768, FIPS 203)
│   ├── partitions.csv             # Custom 16 MB partition table
│   ├── sdkconfig.defaults         # Pinned build config (incl. PSRAM)
│   ├── sdkconfig.defaults.tdongle_s3  # T-Dongle-S3 overlay (no PSRAM)
│   └── dependencies.lock          # Resolved component versions
├── android/                       # Android Bluetooth unlock app
├── desktop/                       # Python CLI + GUI + protocol
├── tests/                         # Python + native (ASan/UBSan) regressions
├── tools/build_wsl.sh             # Reproducible isolated target build (--board tdongle-s3)
├── tools/package_firmware.py      # GitHub release packager (Waveshare; T-Dongle image is attached separately)
├── tools/usb_diagnostics.py       # Read or capture USB drive diagnostics (JSON Lines)
├── tools/verify_sd_encryption.py  # Check a removed card holds only ciphertext
├── docs/                          # Threat model, protocol, validation, etc.
│   └── archive/                   # Original design spec (historical)
├── Logs/CHANGELOG.md              # Release history
├── .github/                       # CI, issue/PR templates, contributing, security policy
└── artifacts/                     # Build outputs (gitignored)
```

## 🛡️ Security Model & Limits

**What it protects:** data at rest on a removed/copied card, and host access gated behind web unlock. **What it does not (yet):**

- 🔑 A short numeric PIN is vulnerable to **offline guessing from a copied card**; PBKDF2 is 10,000 rounds and there is **no device-bound eFuse secret**. Anyone holding the optional recovery key and the card can read the vault.
- 🌐 The controller uses **HTTP over WPA2, not HTTPS**. Each device has its own random Wi-Fi password, shown on its screen while locked, so anyone who can see the screen can join the network (they still need the PIN). Hide it in settings if that matters. Anyone with USB access can operate the vault while it is globally unlocked.
- 🕵️ Names and timestamps are encrypted in the catalog, but raw container headers, file counts, lengths, allocation and access patterns remain observable. Nonces are random 96-bit values, not a counter with a uniqueness guarantee.
- ⚛️ Bluetooth unlock (off by default) is post-quantum sealed. The **web unlock** relies on WPA2-PSK alone (no public-key step to break), and firmware integrity has no Secure Boot. See [`docs/POST_QUANTUM.md`](docs/POST_QUANTUM.md).
- 🚦 Failed attempts are counted across restarts; the delay grows from 2 s to at most 15 minutes per attempt. Settings live in NVS **without flash encryption**. Secure Boot, flash encryption, signed updates and FIDO keys are **not** implemented.
- 🧱 File replacement uses checked writes, flush/sync and a recoverable backup-rename sequence; not a full filesystem journal or a guarantee against arbitrary SD corruption/power loss. There is **no anti-rollback** protection.

**No eFuses are programmed by this project.** Full details in [`docs/THREAT_MODEL.md`](docs/THREAT_MODEL.md).

## 🔮 Roadmap: Reliability & Security

### 🧱 Reliability

- **⚡ USB write throughput**; Writes are now cached and committed in batches (previously ~13 KB/s, one journaled block at a time). The [read-only USB diagnostics capture](docs/USB_DRIVE.md#usb-diagnostics-capture) records versioned JSON Lines for repeatable tests. Still to do: measure on hardware, and make the cache size/idle-commit delay configurable.
- **🧯 Power-loss hardening**; Move beyond backup-rename recovery toward a true transactional/journaled guarantee across arbitrary SD power loss, with stress tests around catalog, credential and volume-root replacement.
- **🔁 In-web volume recovery**; A deliberate "reset/recreate USB volume" action so a stale or undecryptable header can never dead-end the drive without pulling the card.
- **📏 Capacity reclaim/resize**; Grow or reclaim USB-drive capacity after deleting legacy files (currently fixed at creation time).
- **🧪 Expanded on-device validation**; Eject/remount and power-cycle persistence on Windows, maximum (256-entry) catalogs, multi-megabyte transfers, and stack-watermark/minimum-heap measurement under combined Wi-Fi + LCD + USB load.
- **🔌 Transport robustness**; Harden overlapping Wi-Fi/USB operations, USB disconnect mid-transfer, and idle-lock interactions with in-flight writes.

### 🔒 Security

See the [security development continuation roadmap](docs/ROADMAP_SECURITY_DEVELOPMENT.md) for the current checkpoint, next implementation sequence, and software versus physical verification gates.

- **🧬 Device-bound key derivation**; Mix an eFuse-held device secret into the KDF so a copied card is not offline-guessable, and gate reads to the physical device.
- **🧮 Stronger / upgradable KDF**; Higher PBKDF2 cost or a memory-hard function (e.g. Argon2), with versioned on-card format migration.
- **🌐 Authenticated transport**; HTTPS/TLS (or an equivalent authenticated channel) for the portal instead of HTTP-over-WPA2, plus hardened session-token handling.
- **🧊 Platform hardening**; Secure Boot, flash encryption for NVS/settings, and signed OTA updates; enabled only after review and with documented recovery.
- **🔙 Anti-rollback**; Monotonic version/nonce counters to resist restoring an older valid card image, and a defined nonce-allocation policy.
- **🗝️ 2FA**; Optional FIDO/WebAuthn security-key enrollment. (The recovery key is done: [`docs/RECOVERY_KEY.md`](docs/RECOVERY_KEY.md).)
- **🕵️ Metadata minimization**; Reduce observable file counts/lengths/allocation patterns where feasible.
- **🔎 Independent security review**; A third-party audit before any non-disposable use.

### 🧩 Hardware & Apps

- **🔌 LILYGO T-Dongle-S3 support** (hardware checks passed for Wi-Fi unlock and the USB drive; Bluetooth untested, large transfers not yet measured); The same firmware builds for the T-Dongle-S3 USB stick through a per-board pin/display/LED layer, with a 16 KB write cache because the board has no PSRAM. CI already builds a flashable download for it. The 1.2.0 release image cannot enable the USB drive on this board (it runs out of internal RAM); 1.2.1 fixes that. Releases from 1.2.1 attach a single merged image for it. Still to do: Bluetooth and long-transfer checks, and a full release package with separate images like the Waveshare one. See [`docs/T_DONGLE_S3.md`](docs/T_DONGLE_S3.md) and [`docs/ROADMAP_BOARDS_AND_ANDROID.md`](docs/ROADMAP_BOARDS_AND_ANDROID.md).
- **📱 Android manager app**; Connect to, control and manage the vault from a phone instead of joining its Wi-Fi and opening a browser, including a way to recover the encrypted microSD card on another device if the board breaks. [Goals](docs/ROADMAP_BOARDS_AND_ANDROID.md#2-android-manager-app).

## 🤝 Contributing

Contributions are welcome; see [`.github/CONTRIBUTING.md`](.github/CONTRIBUTING.md):

- **📖 Documentation**; Clarify the README/docs, expand the threat model, add validation evidence
- **🐛 Bug Reports**; Open an issue with hardware revision, logs, and reproduction steps
- **💡 Feature Requests**; Open an issue with a `[FEATURE]` tag and the use case
- **🔒 Security Issues**; Follow the [security policy](.github/SECURITY.md); please don't open public issues for vulnerabilities

## 📄 License

Released under the [MIT License](LICENSE.md). © 2026 Pacific Northwest Computers.

The software is provided "as is", without warranty. It is a development build: don't trust it with data you can't afford to lose.

## 📞 Support & Contact

- 📖 **Documentation**: this README and the [`docs/`](docs/) folder
- 🐛 **Bug Reports**: open an issue on GitHub
- 💡 **Feature Requests**: open an issue with a `[FEATURE]` tag
- 💬 **General Support**: [pnwcomputers@pm.me](mailto:pnwcomputers@pm.me)

---

## 📊 Statistics

![GitHub stars](https://img.shields.io/github/stars/Pnwcomputers/esp32-s3-encrypted-vault)
![GitHub forks](https://img.shields.io/github/forks/Pnwcomputers/esp32-s3-encrypted-vault)
![GitHub issues](https://img.shields.io/github/issues/Pnwcomputers/esp32-s3-encrypted-vault)
![GitHub last commit](https://img.shields.io/github/last-commit/Pnwcomputers/esp32-s3-encrypted-vault)

**🔐 Your files, encrypted on the card; unlocked only from your pocket, over a network no one else is on.**

Built with ❤️ for privacy, reliability, and hardware you control.

[⭐ Star this repo](https://github.com/Pnwcomputers/esp32-s3-encrypted-vault) if it's useful!

---

*Updated December 2026*
*Tested on the Waveshare ESP32-S3-LCD-1.47 (rev 0.2; 8 MB PSRAM, 16 MB flash); first checks passed on one LILYGO T-Dongle-S3 with 1.2.1. Development build; use disposable test data until hardware validation and a security review are complete.*
