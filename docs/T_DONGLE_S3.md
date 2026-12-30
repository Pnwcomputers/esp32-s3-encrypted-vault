# LILYGO T-Dongle-S3

The same vault firmware builds for the **LILYGO T-Dongle-S3** (the original
model with the 0.96" screen) as well as the Waveshare ESP32-S3-LCD-1.47. The
board is chosen when the firmware is built; one image runs on one board only.

**Hardware status (one unit, 2026-12-13):** the screen, LED, Wi-Fi portal,
unlock, SD card detection and the encrypted USB drive (create, mount in
Windows, write, read back, delete, eject) work, and files written before an
unplug were read back after replugging. Transfers of many megabytes have not
been measured yet. Bluetooth pairing has not been tested; it is not in use on
this unit. The USB drive needs the
internal-RAM fix in release 1.2.1: the 1.2.0 image boots and
unlocks but cannot enable the drive on this board. Pins, the screen setup and
the LED come from LILYGO's own documentation and examples, checked 2026-12-03:
[product wiki](https://wiki.lilygo.cc/products/t-dongle-series/t-dongle-s3/),
[examples repo](https://github.com/Xinyuan-LilyGO/T-Dongle-S3). Use disposable
test data until the checks below pass.

The T-Dongle-S3 **Dual** (no screen) and **Plus** are different boards and are
not targeted.

## Board facts used

| | Waveshare ESP32-S3-LCD-1.47 | LILYGO T-Dongle-S3 |
|---|---|---|
| Flash | 16 MB | 16 MB Quad-SPI |
| PSRAM | 8 MB octal | **none** |
| Screen | ST7789, 172 x 320 | ST7735, 0.96", 160 x 80 (landscape) |
| Screen pins (MOSI / SCLK / CS / DC / RST / BL) | 45 / 40 / 42 / 41 / 39 / 48 | 3 / 5 / 4 / 2 / 1 / 38 (backlight on when low) |
| microSD (CLK / CMD / D0 / D1 / D2 / D3) | 14 / 15 / 16 / 18 / 17 / 21 | 12 / 16 / 14 / 17 / 21 / 18 |
| Status LED | WS2812 on 38 | APA102, data 40, clock 39 |

The board choice lives in `firmware/main/vault_board.h` and the
`VAULT_BOARD` Kconfig option. The screen uses a small ST7735 driver
(`firmware/main/vault_st7735.c`) with the panel settings LILYGO's examples send.

## Build

```sh
cd firmware
idf.py -B build-tdongle-s3 -D SDKCONFIG=build-tdongle-s3/sdkconfig \
  -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.tdongle_s3" build
```

Or `bash tools/build_wsl.sh --board tdongle-s3` (outputs to
`artifacts/firmware-tdongle-s3/`). Plain `idf.py build` still builds the
Waveshare board.

`sdkconfig.defaults.tdongle_s3` turns PSRAM off, selects the board, shrinks the
LVGL heap to 32 KB and adds the 12 px font for the small screen. It also frees
internal RAM for the USB drive: fewer Wi-Fi buffers, and the Wi-Fi, FreeRTOS,
ring-buffer, heap and screen-interrupt code runs from flash instead of RAM.

CI builds both boards in the `build` check and uploads two downloads:
`esp32-vault-waveshare-s3-lcd-147-<commit>` and `esp32-vault-tdongle-s3-<commit>`.
Each holds `merged-binary.bin`, the separate images with `flash_args`,
`sdkconfig.built`, `BOARD.txt` and `SHA256SUMS`.

## Flash from a browser

The [T-Dongle browser flashing quick start](WEB_FLASHING.md#quick-start-lilygo-t-dongle-s3) covers Spacehuhn, Espressif and Adafruit tools. Use the T-Dongle-S3 image, not the Waveshare build. Flash the CI merged image or the 1.2.1+ T-Dongle release merged image at `0x0`; this resets ESP settings. For a compatible application-only update, select the T-Dongle `esp32_vault.bin` from its CI artifact or local build at `0x10000` without full erase; the Waveshare release application is not interchangeable. Enter BOOT mode as described below. Browser flashing is not yet hardware-verified.

## Flash on Windows

1. Install esptool: `py -m pip install esptool`
2. Unzip the `esp32-vault-tdongle-s3-<commit>` download and open a terminal in
   that folder. Check it with `Get-FileHash -Algorithm SHA256 merged-binary.bin`
   against `SHA256SUMS`.
3. Put the dongle in download mode: **hold its BOOT button while plugging it
   into the USB port**, then let go. This is needed every time, because the
   vault firmware uses the USB port itself.
4. Find the port in Device Manager under **Ports (COM & LPT)** (a new COM port
   appears when you plug it in).
5. Flash the whole image (replace `COM5`):

   ```powershell
   py -m esptool --chip esp32s3 --port COM5 --baud 460800 write-flash 0x0 merged-binary.bin
   ```

   The merged image clears saved NVS settings. For a compatible later update
   that normally preserves them, write only the matching T-Dongle application:
   `py -m esptool --chip esp32s3 --port COM5 --baud 460800 write-flash 0x10000 esp32_vault.bin`
6. Unplug the dongle and plug it back in **without** holding BOOT.

The microSD card sits inside the dongle's USB plug, so insert it before
plugging in. Normal firmware flashing targets internal ESP flash, not the card. Back up the card and use disposable data; eject and lock before unplugging.

## First boot checks

1. **Screen:** "VAULT LOCKED" in orange across the top, then the Wi-Fi name,
   `192.168.4.1`, free space and file count in white, readable left to right.
   Report it if the picture is shifted, mirrored, has a stripe of noise at an
   edge, or the orange shows as blue. If it is only upside down, set screen
   rotation to 180 in Device settings.
2. **LED:** slow blue breathing while locked (patterns in
   [`STATUS_LED.md`](STATUS_LED.md)).
3. **Wi-Fi and portal:** join `MyEarPods` with the password shown on the
   screen, open `http://192.168.4.1`, set or enter the PIN.
4. **Card:** the screen shows the card's free space. "SD card not detected"
   means the card or its pins; report it with the serial log.
5. **USB drive:** press **Enable SD card drive**, copy a few files on, safely
   eject, unplug, plug back in, unlock and compare them. Explorer took 10
   to 30 seconds to show a new 30 GB drive. If it reports "USB drive could not be
   opened", run `python tools/usb_diagnostics.py --port COMx` and send the
   line it prints (`stage=` names the step that failed).
6. **Bluetooth pairing:** the six-digit code shows on the screen.

The serial log starts with `Booting ESP32 Vault on LILYGO T-Dongle-S3`.

## Limits from having no PSRAM

- **Smaller write cache:** USB writes are held in a 16 KB cache (4 blocks)
  instead of 512 KB, so each commit to the card carries fewer blocks. Large
  copies will be noticeably slower than on the Waveshare board. Reads are
  unaffected by this.
- **Tight internal RAM:** Wi-Fi, Bluetooth, the screen, USB and the drive all
  share the chip's 512 KB internal RAM. Measured on one unit with Bluetooth
  off: about 147 KB free when locked and idle, and about 33 KB free (largest
  block 15 KB) with a phone on the Wi-Fi, the vault unlocked and the drive
  open for writing. That is enough to work but leaves little spare.
- **No read-ahead while the drive is writable:** the write cache is reserved
  when the drive is connected, and the memory left is below what read-ahead
  needs, so reads are not sped up. Read-only mode leaves room for it.
- **No background commits:** the second write cache is not allocated, so USB
  writes pause briefly while each batch is committed to the card.
- **Moving a card between boards:** a card unplugged from the Waveshare board
  in the middle of a large write can hold an unfinished write batch too big
  for the T-Dongle to replay. The T-Dongle then refuses to open the drive and
  keeps that batch untouched; unlock once on the Waveshare board to finish it.
  Safely ejecting first avoids this.
- **Screen:** the 160 x 80 screen shows a shorter status (no web address
  prefix, no blank lines). A long SD error message may be cut off; the full
  text is on the web page.

## Release files

- From 1.2.1 each release carries one T-Dongle image,
  `esp32-vault-tdongle-s3-v<version>-merged.bin`, with a `.sha256` file; flash
  it at `0x0` exactly like `merged-binary.bin` above. The CI download and a
  local build give the same image plus the separate files.
- `tools/package_firmware.py` can package this board now. No
  release has that package yet. It holds the separate images, a flashing guide
  for this board, `build-info.json` and checksums, and a build made for the
  other board is refused:

  ```sh
  python tools/package_firmware.py --board tdongle-s3 --build-dir firmware/build-tdongle-s3 \
    --output release-tdongle-s3 --commit "$(git rev-parse HEAD)"
  ```

  For the Waveshare board use `--board waveshare-s3-lcd-147` and
  `--build-dir firmware/build`. The files in both packages have the same names,
  so attach this one to a release as its ZIP and `.zip.sha256`.
