# 🔍 Troubleshooting

Before experimenting, keep a copy of the microSD card. **Never accept a Windows
"format this disk" prompt** for the vault drive; it replaces the logical filesystem.

## Wi-Fi & web portal

### I can't see the `MyEarPods` network
- Make sure the device is powered and the LCD shows status.
- If you enabled **Hidden network**, join it manually by name.
- If you changed the network name/password, the new settings apply only after
  **Restart** or a power cycle.
- The Wi-Fi password is shown on the screen while the vault is locked, unless
  **Hide the Wi-Fi password on screen** is on.
- Lost the Wi-Fi credentials with the password hidden? There is no dedicated physical factory-reset action in the vault firmware. The board's BOOT/RESET controls can enter download mode; a matching merged firmware image resets NVS settings, including Wi-Fi configuration (see [web flashing](WEB_FLASHING.md)). Erasing the entire internal flash also removes firmware and requires reflashing. Neither operation recovers a forgotten vault credential or erases the microSD card. Back up the card first.

### `http://192.168.4.1` won't load
- Phones may drop a Wi-Fi network that has no internet. Choose "stay connected" or
  turn off mobile data while using the portal.
- Type the address exactly; the server rejects other Host names, and HTTPS isn't
  supported.

### The page says I'm logged out after a refresh
That's expected. Session tokens live only in the page; reloading discards them. Unlock
again.

## Unlocking

### Wrong PIN, or unlock is slow
Current firmware counts failed attempts across ordinary power cycles and increases the delay up to 15 minutes, as described in the [security model](../README.md#️-security-model--limits). Wait and try again with the correct credential.

### Setup/storage error instead of "wrong PIN"
The card couldn't be read or written. Check that it's FAT32, inserted fully, and not
write-protected or full. See the serial log (`idf.py monitor`) for details.

### I forgot the PIN/passphrase
If you previously created a recovery key, use it to unlock and set a new PIN on compatible firmware (see [RECOVERY_KEY.md](RECOVERY_KEY.md)). Without the PIN/passphrase or a valid recovery key, the vault cannot be unlocked by resetting Wi-Fi settings or reflashing. See [PROVISIONING_AND_RECOVERY.md](PROVISIONING_AND_RECOVERY.md).

### The board is broken, but I still have the card
Put the card in another board with this firmware and unlock it there. Files stored through the web page or the desktop client can also be read on a computer with the PIN or recovery key: see [Offline use](RECOVERY_KEY.md#offline-use). The encrypted USB drive can't be read that way yet.

## microSD card

### "SD card unavailable" / card not detected
The LCD and the web portal say why the card couldn't be used:

| Message | Fix |
|---|---|
| *SD card is exFAT; reformat it as FAT32* | New cards over 32 GB (SDXC) ship as exFAT. Reformat to FAT32 on a computer first (with no vault data on it); on Linux, `mkfs.vfat -F 32` handles any size. |
| *SD card is NTFS; reformat it as FAT32* | Same fix as exFAT. |
| *SD card has no readable FAT32 filesystem* | The card is blank, GPT-partitioned or corrupted. Reformat to FAT32 (single MBR partition). |
| *SD card not detected; reseat it and restart* | The card didn't respond. Reseat it until it clicks, then power-cycle; try another card if it persists. |
| *SD card is read-only or full* | The card mounted but the vault folders couldn't be created. Check free space and the card's lock switch (adapters). |

The card is checked once at boot, so insert it before plugging in. The firmware never
auto-formats a card that fails to mount.

## USB drive (MSC)

### "USB drive could not be opened."
- Unlock first, and check **USB access** is enabled in Device settings.
- Make sure the card has at least ~66 MB free.
- Older firmware built without PSRAM fails here; rebuild from this repo (PSRAM is
  enabled in `sdkconfig.defaults`).

### The drive doesn't appear after unlock or eject
Unlocking doesn't expose the drive by itself. Press **Enable SD card drive** (or
**Reconnect SD card drive**). If Windows removed the whole USB device, unplug and
replug the cable, then unlock and reconnect.

### I can't lock, or auto-lock doesn't fire
Locking, settings changes and legacy file operations wait until you **safely eject**
the drive in Windows, so cached writes aren't lost. Eject, then lock.

### Writes are slow, or the last files I copied are missing
Writes are cached in RAM and committed to the card in batches. They're still
slower than a plain card reader because every block is encrypted and journaled.
If files from just before unplugging are missing, the stick was pulled before the
cache was committed: always **Eject** first.

### I/O error reading a file
The stored block failed authentication or is missing (corruption, an external edit
to the card, or a power loss outside the journal's protection). The drive fails
closed instead of returning bad data. Restore from your card copy.

## USB CDC desktop tools

### `vault_cli` can't find the device or picks the wrong port
Run `python -m desktop.vault_cli ports` and pass the port explicitly (see `--help`).
Make sure **USB access** is enabled and the device has been restarted after changing
it.

### Commands return "locked"
USB has no unlock command. Unlock through the web portal first.

### An upload was interrupted and now everything says "busy"
The interrupted transfer holds its slot. Lock and unlock the vault, then retry.

## Firmware flashing from a browser

For missing serial ports, BOOT mode, failed connections, incorrect firmware images and safe recovery without formatting the card, see [web flashing troubleshooting](WEB_FLASHING.md#troubleshooting).

## Building

### Build fails with ESP-IDF 6.x or a different 5.x
Use ESP-IDF **5.5.5**, or run `bash tools/build_wsl.sh`, which downloads the pinned
toolchain into a separate cache.

### Native tests fail with LeakSanitizer errors
In containers where LeakSanitizer can't read `/proc`, run
`ASAN_OPTIONS=detect_leaks=0 python tests/run_checks.py`.

---

Still stuck? Open an issue with the board revision, ESP-IDF version, card details and
the `idf.py monitor` log.
