# ESP32 Vault for Android

Pair with the Waveshare vault using the one-time Bluetooth code on its LCD.
Then enter the vault PIN and select **Unlock and mount USB**. The app defaults
to write protection. Clear the checkbox only when you want the computer to
write to the drive. Safely eject on the computer before changing modes.

The board must already have a provisioned vault and a USB drive image created
in the web interface. Keep it plugged into the computer's USB data port. The
phone uses Bluetooth for unlock and export control. File transfers use USB
Mass Storage on the computer. The web interface remains available for setup
and management.

Bluetooth unlock is **off by default** on the vault. Turn on **Bluetooth
unlock** in the vault's web Device settings and restart it. The vault
advertises only while it is locked. After the first pairing, the app opens
straight to the PIN for the last vault it paired with.

## Build

Open this `android` directory in Android Studio with JDK 17, Gradle 8.13 and
Android SDK Platform 36.1 installed. Use **Run** to install on a test phone, or
run `gradle :app:assembleDebug` from this directory. The `android` check on
GitHub runs the same command when a change touches this directory. It proves
that the app compiles, not that it works on a phone.

The phone needs Android 16 QPR2 (API 36.1) or later. The app checks the operating
system's active LE encryption status before enabling the PIN field and again
before writing the PIN. The Bluetooth pairing prompt is separate from the
vault PIN. Enter the pairing code only when it appears on the intended board's
LCD. Nearby devices permission is required.

## Firmware Interface

| Attribute | UUID suffix | Operation |
| --- | --- | --- |
| Service | `399c1000` | Advertised service |
| Result | `399c1002` | Read one status byte |
| Post-quantum unlock | `399c1003` | Offer/read ML-KEM-768 key, write sealed request ([format](../docs/POST_QUANTUM.md)) |

Full UUID form is `399c100N-bc55-482d-a8a2-5fe1776146a1`. The app never
writes the PIN in the clear. For each unlock it asks the vault for a fresh
ML-KEM-768 key pair and reads the encapsulation key in six fragments. It
then seals the mode and PIN with AES-256-GCM under a key derived from an
ML-KEM shared secret, and writes the 1170-byte request in six fragments.
Reading the PIN from a Bluetooth recording therefore requires breaking both
ML-KEM-768 and the link's P-256 key exchange. ML-KEM comes from BouncyCastle
(`bcprov-jdk18on` 1.84) because Android does not expose ML-KEM to apps. The
app requires an ATT MTU of at least 247 bytes.

Mode `0` requests read/write, and `1` requests read-only. Status codes 0
through 8 mean idle, pending, exported, incorrect PIN, retry later, image
missing, storage/export error, eject before changing mode, and sealed request
rejected. Key derivation and media preparation run off the BLE host task.
Exported means the firmware is serving the USB image. The computer then
mounts it on its own schedule.

Firmware from before the post-quantum update has no `399c1003`, and this app
asks for a firmware update. The firmware's legacy plaintext characteristic
`399c1001` exists only when `CONFIG_VAULT_BLE_LEGACY_PIN_UNLOCK` is enabled.

The firmware requires authenticated LE Secure Connections and a 16-byte link
key. The web and BLE controllers share one PIN backoff budget. First pairing
requires access to the LCD, and bonds are stored in the board's NVS. The vault
still requires its PIN for every app unlock. The app clears its credential
entry and wipes the PIN bytes after sealing, and does not save them to disk.
