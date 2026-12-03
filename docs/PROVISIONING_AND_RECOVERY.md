# Setup and recovery status

## Implemented first-use flow

Boot with FAT32 test media, connect to the persistent device Wi-Fi and open http://192.168.4.1. Create and confirm a 6–63-byte PIN/passphrase. The firmware generates a random data key and wraps it under a PBKDF2-derived key. Existing metadata, including a corrupt/truncated file, prevents automatic re-provisioning. Change credentials from the authenticated browser with the current credential.

No buttons, touchscreen, eFuse programming or physical enrollment steps are required. Setup and subsequent unlocking are available through Wi-Fi. Browser session tokens are discarded on reload or restart.

## Recovery limitations

An optional recovery key can unlock the vault and set a new PIN when the PIN/passphrase is forgotten: create it from the unlocked browser session and store it away from the device (see [RECOVERY_KEY.md](RECOVERY_KEY.md)). Without a recovery key, losing the PIN/passphrase loses access to files. There is no FIDO security-key wrapper. Changing/resetting Wi-Fi settings or NVS does not recover the data key. Preserve backups and original SD media before recovery experiments. Metadata and catalog backup renames are for interrupted writes, not forgotten-credential recovery.

Device-bound key derivation remains future design work. Secure Boot and flash encryption are not enabled by this source, and no eFuse-changing commands are included.
