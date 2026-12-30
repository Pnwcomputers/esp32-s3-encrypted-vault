# Recovery key

A recovery key unlocks the vault's SD card when the PIN or passphrase is forgotten. It is optional: cards without one work exactly as before.

## Using it

- **Create:** unlock the vault, open **Recovery key** on the device page (http://192.168.4.1), enter the current PIN and choose **Create recovery key**. The key is shown once, with Copy, Download .txt and Print. Tick **I've saved this recovery key somewhere safe**, then **Done**.
- **Replace:** the same button reads **Replace recovery key** once a key exists. The old key stops working as soon as the new one is saved.
- **Remove:** **Remove recovery key** with the current PIN. Only the PIN unlocks the card afterwards.
- **Unlock:** on the lock screen choose **Forgot your PIN? Use your recovery key**, type the key and a new PIN or passphrase. The vault unlocks, the new PIN replaces the old one, and the recovery key keeps working.

Changing the PIN never changes the recovery key, and creating or replacing a recovery key never rewrites `vault.meta`, the file index or any file contents.

Anyone holding both the recovery key and the SD card can read the vault. Keep the key away from the device, for example in a password manager or on paper in a separate place.

## Code format

The key is a random 128-bit secret from the ESP32-S3 hardware RNG, shown as 30 characters in six groups of five:

```
000G4-0R40M-30E20-9185G-R38E1-W7P8Z
```

- Alphabet: Crockford base32, `0123456789ABCDEFGHJKMNPQRSTVWXYZ` (no I, L, O or U).
- Payload: 150 bits, most significant bit first = 128-bit secret followed by a 22-bit check.
- Check: the first 22 bits of `SHA-256("PNWC-VAULT-RECOVERY-v1" || secret)`.
- Input is forgiving: case, dashes and spaces are ignored, `O` reads as `0`, `I` and `L` read as `1`.
- A failed check means a typo. The device reports it without reading the card and does not count it as a failed unlock attempt. A well-formed key that does not match the card is counted, under the same retry delay as PIN attempts.

Test vector: secret `000102030405060708090a0b0c0d0e0f` encodes as `000G4-0R40M-30E20-9185G-R38E1-W7P8Z`.

## On-card record

`/vault/recovery.key`, 108 bytes, little-endian, written atomically (temporary file, fsync, rename):

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | magic `0x564C5452` ("VLTR") |
| 4 | 1 | version, 1 |
| 5 | 3 | reserved, zero |
| 8 | 4 | PBKDF2 iterations (10,000) |
| 12 | 4 | key ID, random; shown as `XXXX-XXXX` so a saved copy can be matched to the card |
| 16 | 32 | salt, random |
| 48 | 12 | AES-GCM nonce, random |
| 60 | 32 | wrapped data key |
| 92 | 16 | AES-GCM tag |

- Wrapping key: `PBKDF2-HMAC-SHA256(password = the 16 secret bytes, salt, iterations, 32 bytes)`.
- The data key (the same key `vault.meta` wraps under the PIN) is encrypted with AES-256-GCM; bytes 0–47 are the additional authenticated data, so the header cannot be altered.
- A fresh salt and nonce are drawn for every create or replace.

PBKDF2 adds little for a 128-bit random secret, but reuses the firmware's existing primitive and is available on Android and desktop (`PBKDF2WithHmacSHA256`, Python `hashlib.pbkdf2_hmac`), so an offline reader can use the same key.

## Compatibility

- `vault.meta` stays at version 1 and is unchanged by every recovery-key operation, so cards and older firmware are unaffected. Older firmware ignores `recovery.key`; while running older firmware the recovery key can't be used, but it is still valid when newer firmware returns.
- Unlocking with the recovery key writes a new `vault.meta` (fresh salt and nonce) under the new PIN, the same way **Change vault credential** does.

## Offline use

`tests/recovery_reference.py` is an independent implementation of the format, used by the host checks to cross-check the firmware. With the `cryptography` package installed it can unwrap the data key from a card read on a computer:

```
python3 tests/recovery_reference.py unwrap /path/to/card/vault/recovery.key XXXXX-XXXXX-XXXXX-XXXXX-XXXXX-XXXXX
```

### Read phone and desktop files without the board

`tools/extract_vault_files.py` reads the files that were stored through the web page or the desktop client, straight from the card. It works with the PIN or passphrase, or with the recovery key:

```sh
python -m pip install cryptography
python tools/extract_vault_files.py list /path/to/card
python tools/extract_vault_files.py extract /path/to/card --output recovered
python tools/extract_vault_files.py extract /path/to/card --output recovered --recovery-key
```

- It asks for the PIN or recovery key and doesn't show what you type. Neither can be given on the command line.
- It only reads the card. Mount the card read-only if you can, so the computer doesn't write to it either.
- Each file is checked with the same tags as on the device. A changed, damaged or cut-off file is refused, the other files are still extracted, and the tool ends with an error code.
- It refuses an output folder on the card or one that already holds files. The extracted files are **not encrypted**.
- It **doesn't read the encrypted USB drive** (**ESP32 VAULT**), only the phone and desktop file area. That is part of the offline-recovery plan in [ROADMAP_BOARDS_AND_ANDROID.md](ROADMAP_BOARDS_AND_ANDROID.md).

A host test writes cards with the firmware's own storage code and compares the extracted files with the originals. No card written by a real board has been read with it yet.

## Limits

- The key is shown over the device's local HTTP page, with the same WPA2-only protection as the PIN (see THREAT_MODEL.md).
- Copy uses the browser clipboard; some browsers block it on a plain-HTTP page, in which case select the key or use Download.
- If the page is closed or the vault auto-locks before the key is saved, replace it to get a new one; the device keeps no readable copy.
- No QR code is generated, because the page works offline and would need a QR library built into the firmware.
