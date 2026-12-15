# Flash firmware from a web browser

These procedures describe how to install prebuilt ESP32 Vault firmware using
Web Serial instead of Python, ESP-IDF or Arduino IDE. They are source-checked,
not yet tested on the two physical boards using a browser. The browser tools below are generic serial flashers, not the
vault's own Wi-Fi unlock portal. Flashing does not require your vault PIN, recovery key or microSD contents.
Never enter those secrets into a third-party flasher.

> **Development firmware: use disposable test data.** Back up the microSD
> card and verify that you know the existing vault credential before updating.
> Safely eject the mounted USB volume, lock the vault, unplug the device, then
> remove the card while unpowered if practical. Never format a card to fix a
> firmware flashing problem. A firmware reset does not recover forgotten
> vault credentials.

## Quick start: Waveshare ESP32-S3-LCD-1.47

Use the non-touch USB-A model with 16 MB flash and 8 MB PSRAM. Do not use
the T-Dongle image or assume other 1.47-inch variants are compatible.

1. Back up the card, eject the drive, lock and unplug. Download the
   Waveshare release archive from [Releases](https://github.com/Pnwcomputers/esp32-s3-encrypted-vault/releases/latest)
   or the `esp32-vault-waveshare-s3-lcd-147-<commit>` CI artifact. Extract
   and verify the checksums as described below.
2. Hold BOOT while inserting the USB-A plug, then release. If the port
   does not appear, use the documented BOOT + RESET sequence: hold BOOT,
   press and release RESET, then release BOOT. See the official
   [Waveshare hardware overview](https://docs.waveshare.com/ESP32-S3-LCD-1.47),
   [flashing instructions](https://docs.waveshare.com/ESP32-S3-LCD-1.47/Firmware-Flashing)
   and [FAQ](https://docs.waveshare.com/ESP32-S3-LCD-1.47/FAQ).
3. Open [Spacehuhn](https://esptool.spacehuhn.com/) or either alternative
   below in desktop Chrome/Edge. Connect to the new serial port.
4. Select exactly one of the following layouts:

   | Mode | File | Hex address |
   | --- | --- | --- |
   | Full install (CI, one file) | `merged-binary.bin` | `0x0` |
   | Release install (three files, together) | `bootloader.bin` | `0x0` |
   | Release install (continued) | `partition-table.bin` | `0x8000` |
   | Release install (continued) | `esp32_vault.bin` | `0x10000` |
   | Compatible app-only update (one file) | `esp32_vault.bin` | `0x10000` |

5. For the three-file release layout, follow the release's included
   FLASHING.md (including its flash-header options, if specified). If the
   browser cannot apply the required options, use the documented CLI.
   Leave full erase off. A merged image still resets saved settings.
   Program and wait for success, then disconnect.
6. Unplug, insert the test card if removed, and plug in without BOOT.
   Check the 1.47-inch LCD, Wi-Fi join information and vault portal.
   Complete [reboot and check](#6-reboot-and-check).

## Quick start: LILYGO T-Dongle-S3

Use the original 0.96-inch display model with 16 MB flash and no PSRAM.
The Plus and Dual versions are not established targets of this firmware.

1. Back up the card, eject the drive, lock and unplug. Download the
   T-Dongle-specific merged binary and matching checksum from
   [Releases](https://github.com/Pnwcomputers/esp32-s3-encrypted-vault/releases/latest)
   (1.2.1 or newer), or the `esp32-vault-tdongle-s3-<commit>` CI artifact.
   Extract any ZIP and verify the checksum. Do not use the Waveshare build
   or T-Dongle release 1.2.0.
2. Hold the dongle's BOOT button while inserting it into the computer's
   USB-A port, then release. See the
   [LILYGO quick start](https://wiki.lilygo.cc/products/t-dongle-series/t-dongle-s3/quick-start.html).
3. Open [Spacehuhn](https://esptool.spacehuhn.com/) or either alternative
   below in desktop Chrome/Edge. Connect to the new serial port.
4. Select exactly one row from this table:

   | Mode | File | Hex address |
   | --- | --- | --- |
   | Full install (release 1.2.1+) | `esp32-vault-tdongle-s3-v<version>-merged.bin` | `0x0` |
   | Full install (CI) | `merged-binary.bin` | `0x0` |
   | Compatible app-only update (T-Dongle CI) | `esp32_vault.bin` | `0x10000` |

5. Leave full erase off for normal updates. A merged image resets saved
   settings regardless. Program and wait for success, then disconnect.
6. Unplug; reinsert the microSD in the slot inside the USB plug if removed;
   reconnect without BOOT. Check the small LCD and Wi-Fi credentials.
   Follow [reboot and check](#6-reboot-and-check) and the
   [T-Dongle first boot checks](T_DONGLE_S3.md#first-boot-checks).
   The encrypted volume may take 10–30 seconds to appear on Windows
   (measured on a new 30 GB test drive; other cards may differ).

Both quick starts use the same browser tools, but the board binaries are
not interchangeable. Physical browser flashing has not yet been tested.

## 1. Choose the correct firmware

Download from [GitHub Releases](https://github.com/Pnwcomputers/esp32-s3-encrypted-vault/releases/latest)
or the latest successful [main CI build](https://github.com/Pnwcomputers/esp32-s3-encrypted-vault/actions/workflows/ci.yml?query=branch%3Amain)
(artifact downloads require a GitHub login). Extract ZIP archives first.

| Hardware | Release files | CI artifact |
| --- | --- | --- |
| Waveshare ESP32-S3-LCD-1.47 USB-A | `bootloader.bin`, `partition-table.bin`, `esp32_vault.bin` | `esp32-vault-waveshare-s3-lcd-147-<commit>` |
| LILYGO T-Dongle-S3 (original 0.96-inch display) | `esp32-vault-tdongle-s3-v<version>-merged.bin` (1.2.1 or newer) | `esp32-vault-tdongle-s3-<commit>` |

Both CI artifacts contain `merged-binary.bin`, `esp32_vault.bin`, `flash_args`,
`BOARD.txt`, `sdkconfig.built` and `SHA256SUMS`, plus the bootloader and
partition table in their original subdirectories. The Waveshare release
packager also includes a board-specific `FLASHING.md` and payload checksums.
The T-Dongle release layout documented here provides the merged image only;
for an application-only T-Dongle update use its standalone CI or local-build
application, not the similarly named Waveshare release app. Read BOARD.txt to confirm the build target.
Both boards identify as ESP32-S3, so automatic chip detection alone cannot
identify the correct board image. Do not mix board images or build versions.
The T-Dongle 1.2.0 firmware cannot enable the encrypted USB drive.

Verify the downloaded binary hashes before giving them to the flasher:

- Windows PowerShell: `Get-FileHash -Algorithm SHA256 .\merged-binary.bin`
  (substitute the actual file name and repeat for each selected binary).
- Linux: `sha256sum -c SHA256SUMS` from the extracted directory, or
  `sha256sum <filename>` for an individual file.
- macOS: `shasum -a 256 <filename>`.

Compare against the corresponding project-published SHA256SUMS entry or
matching T-Dongle `.sha256` file. For a T-Dongle release on Linux, run
`sha256sum -c esp32-vault-tdongle-s3-v<version>-merged.bin.sha256` with the
actual version substituted and both files in the same directory. Hashes verify download integrity, not an
independent signature or firmware security certification.

## 2. Pick a flashing layout

All addresses below are hexadecimal **for this repository's ESP32-S3 builds**.
Check the matching build's flash_args when available.

| Installation type | Binary | Address |
| --- | --- | --- |
| Full install, either board (CI) | `merged-binary.bin` | `0x0` |
| Full install, T-Dongle release 1.2.1+ | `esp32-vault-tdongle-s3-v<version>-merged.bin` | `0x0` |
| Separate Waveshare release images (all three rows together) | `bootloader.bin` | `0x0` |
| Same separate-image install | `partition-table.bin` | `0x8000` |
| Same separate-image install | `esp32_vault.bin` | `0x10000` |
| Compatible application-only update, either board | `esp32_vault.bin` | `0x10000` |

Use either a merged image or the separate files, not both. For an
application-only update, use the matching board's standalone app from a
Waveshare release (Waveshare only), board-specific CI artifact or local
build. Do not write a merged image at 0x10000. For CI separate files use the
paths in `flash_args` (bootloader/ and partition_table/ subdirectories).

- **Merged raw image:** the padding between the bootloader, partition table
  and application covers the NVS settings region. Writing this image clears
  that region even with erase-all disabled. This resets Wi-Fi settings and
  other NVS-backed state; it is not a whole-chip erase or a secure wipe.
  See [Espressif raw merge format](https://docs.espressif.com/projects/esptool/en/latest/esp32s3/esptool/basic-commands.html#raw-output-format).
- **Application only:** intended to preserve settings when the installed
  bootloader and partition layout are compatible with the new firmware.
  Check release notes for required full installations. Do not erase flash.
  Settings migration or firmware NVS recovery can still reset incompatible
  settings; preservation is not guaranteed across arbitrary versions.
- **Separate files:** writes the listed regions without normally erasing
  NVS; the Waveshare release package explicitly says no erase-flash step is
  needed. For a deliberate clean install on an expendable device only, a
  full erase is optional and removes all internal flash contents. Do not
  use these instructions on hardware with Secure Boot or flash encryption
  already enabled; follow its provisioning/recovery documentation instead.
- Normal flashing targets the ESP's internal flash, not the microSD card.
  Keep card backups anyway. Do not change eFuses, Secure Boot or flash
  encryption settings.

## 3. Prepare the device and browser

1. Use current desktop Chrome or Edge on Windows, macOS or Linux.
   [Web Serial](https://developer.mozilla.org/en-US/docs/Web/API/Web_Serial_API)
   requires a supported browser, HTTPS and OS device permissions. Desktop
   Chrome/Edge are the recommended baseline, not an exhaustive compatibility
   list; Safari/iOS are outside this workflow, and other browsers/mobile
   combinations have not been tested for this project.
2. Close serial monitors, desktop vault tools and other flasher tabs.
3. Hold the board's BOOT button while plugging it into USB, then release.
   This selects the ROM download mode instead of running the vault firmware.
   See [T-Dongle board notes](T_DONGLE_S3.md) for the LILYGO board.
4. Use a reliable USB data connection. Identify the new serial port
   (Device Manager on Windows). Disconnect other ESP devices if necessary.
5. If selectable, start at 115200 baud for reliability. Higher speeds can
   be tried after a successful connection.

## 4. Spacehuhn ESP Web Tool (recommended browser option)

Open [Spacehuhn ESP Web Tool](https://esptool.spacehuhn.com/).

1. Select Connect and grant access to the newly appearing serial port.
   Use the operating system's serial port, not a USB storage volume.
2. Confirm that the detected chip is ESP32-S3.
3. Choose the verified local binary or add the separate firmware rows from
   the table above. Enter each correct flash address.
4. Leave whole-flash erase disabled for normal updates. Check that there
   are no unintended file rows and that the selected board matches.
5. Select Program and wait for successful completion in the output.
   Do not disconnect or power off during programming.
6. Disconnect the serial session and close the flasher.

If an address field already displays a fixed `0x` prefix, enter only
the hexadecimal digits (e.g. `0`, `8000`, `10000`).

See the [Spacehuhn walkthrough](https://docs.spacehuhn.com/blog/espwebtool/)
and [source code](https://github.com/SpacehuhnTech/espwebtool). The tool's
documentation states that firmware processing occurs locally in the browser.

## 5. Alternative browser flashers

### Espressif ESP Tool (official esptool-js)

Open [Espressif ESP Tool](https://espressif.github.io/esptool-js/).
In the Program section, connect to the serial port, check the chip,
add the file/address rows from the table and program. Leave Erase all
unchecked for normal updates. Keep flash mode, frequency and size as encoded
in the image where the tool offers Keep, unless the selected release's
FLASHING.md or build flash_args explicitly requires overrides. For example,
the Waveshare release packager specifies DIO, 16 MB and 80 MHz for its
three-file install; the source build defaults use QIO. Do not infer the
release header options from source defaults or chip detection. If required
options cannot be selected, use the matching release/build's CLI instructions.

[Documentation](https://espressif.github.io/esptool-js/docs/) |
[Source](https://github.com/espressif/esptool-js)

### Adafruit WebSerial ESPTool

Open [Adafruit WebSerial ESPTool](https://adafruit.github.io/Adafruit_WebSerial_ESPTool/).
Connect using the baud selector and Connect button. Choose local `.bin`
files in the available rows and enter hexadecimal digits after each fixed
`0x` prefix. The tool provides four rows; only use populated rows with unique
addresses. Click Program, not Erase, for an ordinary update. Leave the
passthrough reset option at its normal default. If required flash-header
options cannot be set, use the matching CLI procedure. Adafruit's separate
CircuitPython/UF2 steps do not apply to this vault firmware.

[Adafruit instructions](https://learn.adafruit.com/circuitpython-with-esp32-quick-start/web-serial-esptool) |
[Source](https://github.com/adafruit/Adafruit_WebSerial_ESPTool)

These are external tools, not project-hosted installers. Browser interfaces
and support can change. Use the linked official sites and release files,
not third-party firmware mirrors. No browser flashing test on either physical
vault board is claimed by this guide; the addresses are based on the
repository's existing CLI instructions and packaging.

## 6. Reboot and check

1. Unplug; reinsert the test microSD card if removed; plug in normally
   without holding BOOT.
2. Confirm the LCD shows the vault status. After a full merged install,
   expect newly initialized Wi-Fi settings; a separate-file or app-only
   update may retain settings if compatible. If the screen is blank or
   the old firmware runs, stop and check board and flash layout.
3. Connect to the vault's Wi-Fi and open its local portal
   (`http://192.168.4.1`). Use the existing credential for an existing
   vault, or set one for a new test card.
4. Enable the USB drive, confirm it mounts, test a small disposable file,
   safely eject and lock. See [hardware validation](HARDWARE_VALIDATION.md).
5. Update the Android manager app as required by the firmware release.

## Troubleshooting

| Symptom | Action |
| --- | --- |
| No serial port appears | Re-enter BOOT mode, try another USB data port/cable, check OS permissions or the appropriate USB bridge driver if present. |
| Port busy / access denied | Close serial monitors and other tabs; on Linux check serial group/device permissions. |
| Connection stalls | Replug in BOOT mode, lower baud to 115200 and reconnect. |
| Flash fails or verification reports an error | Do not assume success; recheck file hash, address, board and connection. Retry in ROM download mode. |
| Flash succeeds but screen is wrong or firmware will not boot | Check board-specific image and matching build offsets; re-enter BOOT mode and reflash correct firmware. |
| Browser tool unavailable | Use the [CLI installation instructions](../README.md#flash-prebuilt-firmware-no-toolchain-needed) instead. |
| Windows asks to format the vault drive | Cancel; do not format. See [troubleshooting](TROUBLESHOOTING.md). |

## Verification record (2026-12-14)

- Manufacturer specifications and download mode: checked against Waveshare
  hardware/flashing/FAQ pages and LILYGO's original T-Dongle-S3 quick start.
- Firmware filenames and offsets: checked against the repository CI workflow,
  `tools/package_firmware.py`, `firmware/partitions.csv`, board SDK defaults
  and README. Actual downloaded release/CI binary hashes were not independently
  computed in this documentation review; users must verify their downloads.
- Browser operations: checked against the published tool pages and upstream
  instructions. No live serial programming or physical hardware verification
  was performed. Treat the browser options as candidates pending testing.
- Hardware acceptance before calling any tool verified: record board/revision,
  firmware tag or commit, binary SHA-256, browser/OS and flasher version;
  test a clean install, then a compatible app-only update with known Wi-Fi
  settings and a backed-up disposable test card. Confirm settings behavior,
  unlock, mount, write/read-back checksum, safe eject, lock and reboot.
  Record failures as well as passes. Repeat for each board and tool claimed.

References reviewed: the three tool pages and documentation above,
[Espressif ESP32-S3 flashing guide](https://docs.espressif.com/projects/esptool/en/latest/esp32s3/esptool/flashing-firmware.html),
and [boot mode selection](https://docs.espressif.com/projects/esptool/en/latest/esp32s3/advanced-topics/boot-mode-selection.html).

Back to [README](../README.md) | [Local installation](INSTALLATION.md) |
[T-Dongle-S3](T_DONGLE_S3.md) | [Troubleshooting](TROUBLESHOOTING.md)
