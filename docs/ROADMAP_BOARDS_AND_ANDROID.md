# Roadmap: T-Dongle-S3 support and the Android manager app

> The current order of work is in [TODO.md](../TODO.md).

Section 1 is in progress: the T-Dongle-S3 build exists (see
[`T_DONGLE_S3.md`](T_DONGLE_S3.md)) and passed its first hardware checks on one
unit on 2026-12-13 with release 1.2.1. Large copies and Bluetooth are not tested.
Section 2 is planned and not started.

## 1. LILYGO T-Dongle-S3 as a second board

Goal: build the same vault firmware for the **LILYGO T-Dongle-S3** USB-A stick
as well as the **Waveshare ESP32-S3-LCD-1.47**, from one source tree.

### What the T-Dongle-S3 has

From LILYGO's own documentation
([product wiki](https://wiki.lilygo.cc/products/t-dongle-series/t-dongle-s3/),
[quick start](https://wiki.lilygo.cc/products/t-dongle-series/t-dongle-s3/quick-start.html),
[examples repo](https://github.com/Xinyuan-LilyGO/T-Dongle-S3)), checked
2026-12-03. Confirm against the schematic for your exact board revision before
flashing.

| | Waveshare ESP32-S3-LCD-1.47 (current) | LILYGO T-Dongle-S3 |
|---|---|---|
| Flash | 16 MB | 16 MB (Quad-SPI) |
| **PSRAM** | 8 MB octal | **None** (LILYGO wiki: "has no PSRAM") |
| Display | ST7789, 172 x 320 | ST7735, 0.96″, 160 x 80 |
| Display pins (MOSI / SCLK / CS / DC / RST / BL) | 45 / 40 / 42 / 41 / 39 / 48 | 3 / 5 / 4 / 2 / 1 / 38 |
| microSD bus | SDMMC 4-bit | SDMMC 4-bit (card slot hidden inside the USB-A plug) |
| microSD pins (CLK / CMD / D0 / D1 / D2 / D3) | 14 / 15 / 16 / 18 / 17 / 21 | 12 / 16 / 14 / 17 / 21 / 18 |
| Status LED | WS2812, one data line (GPIO38) | APA102, data GPIO40 + clock GPIO39, BGR order |
| Button | None | BOOT button, GPIO0 |
| Extra | — | QWIIC connector (UART on GPIO43/44 by default) |
| USB | USB-A plug, straight into the host | USB-A plug, straight into the host |

Note: some third-party listings say the T-Dongle-S3 has 8 MB PSRAM. LILYGO's
own wiki says it has none and its examples build with PSRAM disabled, so plan
for none.

Display pins come from LILYGO's examples and the
[espp T-Dongle-S3 component](https://components.espressif.com/components/espp/t-dongle-s3);
the LILYGO wiki's pin table lists only the LED, SD card, button and QWIIC pins.

### What porting would take

Done in the first port: steps 1, 3, 4 and 6 (as `vault_board.h`, a Kconfig
choice and `sdkconfig.defaults.tdongle_s3`), step 2's smaller write cache
(4 blocks, 16 KB, in internal RAM) and smaller LVGL buffers, and step 7's CI
builds. Free memory was measured on one unit with Bluetooth off (see
[`T_DONGLE_S3.md`](T_DONGLE_S3.md#limits-from-having-no-psram)). Still open: the
heap budget with Bluetooth on, the rest of the hardware checklist, full release
packages per board, and the optional button.

1. **Board abstraction.** Move the pins, display driver and resolution, LED
   type and PSRAM expectations out of `main.c` and `status_led.c` into one
   board header per target (for example `boards/waveshare_s3_lcd_147.h` and
   `boards/lilygo_t_dongle_s3.h`), chosen by a Kconfig option. Give each board
   its own `sdkconfig.defaults` overlay so the Waveshare build keeps octal
   PSRAM and the T-Dongle build turns it off.
2. **Memory without PSRAM (the main risk).** The Waveshare build only got the
   USB drive working after PSRAM was enabled: Wi-Fi, LVGL, TinyUSB and the HTTP
   server together left too little internal SRAM for the drive state. The
   T-Dongle-S3 has only the ESP32-S3's 512 KB internal SRAM, so the port needs:
   - a much smaller host write cache than today's 512 KB (or none);
   - smaller LVGL draw buffers for the 160 x 80 screen;
   - a measured heap budget with Wi-Fi, BLE, USB and the drive all running,
     and possibly turning one radio off while the drive is exported.
   Expect lower write throughput than the Waveshare board.
3. **Display.** Add the ST7735 panel (160 x 80, with the panel's column/row
   offsets) and lay out the status screen for a much smaller area. The
   six-digit Bluetooth pairing code still fits, so BLE pairing can stay
   LCD-based.
4. **Status LED.** Add an APA102 (two-wire, data + clock) driver next to the
   WS2812 one, keeping the same LED patterns from `docs/STATUS_LED.md`.
5. **Button (new option).** GPIO0 is the boot strap pin, so it can only be read
   after boot. It could serve as a physical lock button or a "confirm pairing"
   press. Optional, and kept out of the first port.
6. **microSD.** Same 4-bit SDMMC bus with different pins, so only the pin
   mapping changes. The card sits inside the USB plug, so it can't be swapped
   while the stick is plugged in.
7. **Releases and checks.** Build both targets in CI, publish separate release
   images per board, and repeat the hardware validation checklist on the
   T-Dongle-S3 (mount, read/write, eject, power-cycle, heap watermarks).

## 2. Android manager app

Goal: a full Android app to connect to, control and manage the vault, so day
to day use doesn't need joining the device's Wi-Fi and opening a browser. The
current `android/` app only pairs over Bluetooth and unlocks/mounts the drive;
the manager app grows that into the main way to run the device. Its design is
being worked on separately; this entry records the goals.

- **Connect and control:** find and connect to the vault, unlock, lock, choose
  read-only or read-write, and see its status without the web portal.
- **Manage:** device settings (Wi-Fi, idle lock, USB access, LED, display),
  PIN/passphrase changes, and USB drive creation, all from the phone.
- **Recover the SD card if the board is lost or broken:** a way to regain
  access to the encrypted microSD card on another device, for example by
  reading the card on the phone through a USB card reader, or moving it to a
  replacement board. The data key is wrapped by the PIN and, if one was
  created, by the [recovery key](RECOVERY_KEY.md), so the card plus either one
  is enough. On a computer, `tools/extract_vault_files.py` reads the phone and
  desktop files from a card (see [RECOVERY_KEY.md](RECOVERY_KEY.md#offline-use));
  no tool reads the encrypted USB drive off the device yet.
  This ties into the device-bound-key item in [ROADMAP.md](../ROADMAP.md): once
  a device-bound secret is mixed into the PIN's key, a broken board would lock
  the card for good unless a recovery key was set up first. Both need to be
  designed together.
- **Works with both boards** (Waveshare and T-Dongle-S3).
- **Security bar stays the same:** the PIN is never saved on the phone, and
  the control channel stays authenticated and encrypted.
