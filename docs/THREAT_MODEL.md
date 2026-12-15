# Current security model

The primary control surface is the device's persistent WPA2 SoftAP and HTTP page. There are no application buttons or touch inputs. Internet access is unnecessary; the local radio remains active while unlocked.

## Implemented boundaries

- A random AES-256 data key encrypts file chunks and the catalog with GCM. Chunk AAD binds file ID, chunk number and length. Download lengths and container dimensions are checked against the authenticated catalog.
- PBKDF2-HMAC-SHA256 with the existing 10,000-round format derives the key used to wrap the data key. Wrong credentials fail GCM authentication.
- Web protected endpoints require a random page session token. Settings and credential changes also require the existing credential. Unlock and credential failures share one retry delay: 2^n seconds for the first five, then 1, 2, 4, 8 and at most 15 minutes per attempt. The failure count is kept in NVS, so a power cycle restarts the current delay instead of clearing it.
- USB file commands require the device's global unlocked state. There is no USB unlock command. HTTP operations, USB commands and automatic locking serialize storage access.
- USB Mass Storage exposes an encrypted SD-backed FAT32 volume only while unlocked. Authenticated roots/maps/blocks bind volume and address; a redo journal protects logical updates once committed; up to ~1 s of acknowledged writes live only in RAM until the next commit, so removal without eject can lose them. Legacy mutations are blocked while exported. Automatic locking waits until host eject; manual locking/settings changes also require eject. See USB_DRIVE.md.
- Bluetooth unlock seals the PIN with a fresh single-use ML-KEM-768 key pair and AES-256-GCM inside the authenticated LE Secure Connections link, so reading a recorded unlock needs both ML-KEM-768 and P-256 broken. The plaintext-PIN characteristic is compiled out by default. See [POST_QUANTUM.md](POST_QUANTUM.md), which also lists the quantum exposure of every layer.
- Locking erases the active data key and clears the in-memory catalog, closes transfers and removes the current upload temporary file. Browser status requests do not postpone idle locking.

## Limits and deferred goals

A copied SD card permits offline PIN/passphrase guessing: there is no hardware-held device secret in key derivation. A short numeric PIN is not offline-guess resistant. PBKDF2 cost strengthening and format migration remain future work.

HTTP does not provide end-to-end TLS protection. WPA2 protects the local link only within its trust assumptions, and that protection depends on the PSK being secret. Each device makes its own random WPA2 password (about 79 bits) on first boot, replacing the shared factory password of older firmware, and shows it on the screen while locked (optionally as a join QR code). Anyone who can see the screen, or who learns the password, can join the AP and reach the unlock portal (`/`, `/api/status`, `/api/unlock`): status metadata and the throttled online PIN-guessing surface. Hide the password from the screen in settings if casual viewing is a concern. Browser session tokens are bearer secrets. The vault is globally unlocked for USB, so any connected host can use it while unlocked. An authorized/compromised browser or host can copy plaintext.

Filename and timestamp catalog fields are encrypted, but raw file container headers expose dimensions and identifiers. File counts, lengths, access patterns and storage allocation remain observable. Random 96-bit nonces have probabilistic collision risk; no persistent nonce counter is implemented.

NVS configuration is not protected by flash encryption in this build. Secure Boot, signed firmware updates, anti-rollback counters and FIDO security-key support are not implemented. The retry counter in NVS can be reset by someone who can reflash or erase the chip. The optional recovery key ([RECOVERY_KEY.md](RECOVERY_KEY.md)) is a second wrapping of the data key under a random 128-bit secret: anyone holding it and the card can read the vault, and wrong recovery keys share the PIN retry delay. Detected retry storage failures now block new authentication in the running session; unexpected retry read errors stop startup. Attempts are now reserved in NVS before credential verification in the current web and BLE paths, and successful completion clears the reservation. Power loss after reservation is intended to consume the attempt, but physical power-cut behavior is untested. Missing records are accepted in development; card substitution, NVS erase or replay can still undermine the budget. This is not a rollback-resistant production policy. No eFuses are modified.

Checked file writes and backup rename recovery improve interruption handling but do not guarantee transaction durability across all FAT/SD power failures. Card cloning, replay, deletion, physical probes, fault injection, side channels and malicious firmware are outside the current protection boundary. There has been no independent security audit.

See the [production security plan](PRODUCTION_SECURITY.md), [device key migration proposal](DEVICE_KEY_MIGRATION.md) and [production acceptance matrix](PRODUCTION_ACCEPTANCE.md). See the [certification and tamper-resistance roadmap](CERTIFICATION_AND_TAMPER_RESISTANCE.md) for production design and evaluation criteria.
