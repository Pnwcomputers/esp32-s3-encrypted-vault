# Encrypted media migration preflight

This is a read-only preparation step, not DEK rotation or an authenticated
media reader. It is intended to prevent an operator from starting a
future migration using an unverified backup.

## Evidence from the current format

The repository's [storage header](../firmware/main/vault_storage.h) defines
the vault metadata, encrypted index and file directory. The
[USB drive format](USB_DRIVE.md) also has a volume root, allocation maps,
segment files and a journal. The existing
[recovery key](RECOVERY_KEY.md) wraps the same DEK as the PIN wrapper.
All of these records must be considered in a migration, including
temporary/backup files and pending journals. Copying only the user files
or changing the PIN is not a DEK rotation.

`tools/extract_vault_files.py` reads the phone and desktop files offline
(see [recovery key](RECOVERY_KEY.md#offline-use)), but there is no offline
reader for the encrypted FAT32 volume. A matching SHA-256 inventory cannot establish
that GCM tags, allocation maps, authenticated index or journal are valid.
The utility does not decrypt, repair, replay, remove or modify anything.

## Procedure

1. Safely eject and lock the source on the existing firmware. Power off
   before removing the card. Keep the old device and credentials available.
2. Use a trusted computer and an offline, read-only mount or hardware
   write blocker. Create a separate verified backup using a suitable
   imaging or copy tool. This preflight does not create the backup.
3. Compare the source and backup **vault directories**, not the whole
   raw card image. For example, from the repository root:

   ```sh
   python tools/verify_vault_snapshot.py /mnt/source/vault /mnt/backup/vault
   ```

   The utility compares relative paths, directory/file types, file sizes
   and streaming SHA-256 digests, including hidden and unknown records.
   It re-inventories the source and checks stat information for common
   concurrent changes. It rejects symlinks/special files and overlapping
   trees. This is not atomic snapshotting on a live filesystem, an
   adversarial path-resolution security boundary or proof of raw-media
   equivalence. Use trusted offline mounts; reads may otherwise update
   access-time metadata at the OS level.
4. Exit 0 means byte-level match with no listed preflight warning.
   Exit 1 is an I/O or unsupported/unstable tree error; exit 2 is a
   difference; exit 3 is a matching tree with missing main metadata or
   a temporary/backup/journal record that needs review. None of these
   results alone authorizes a migration.
5. Retain the original and verified backup. An authenticated reader
   must validate the old vault and resolve any pending journal before
   an actual migration. Do not delete a journal or backup record just
   to pass a check.

Routine output includes counts, not file names, paths or digest lists.
Treat the old ciphertext and old wrappers as sensitive even after
migration. A file copy does not capture deleted data, slack, partition
metadata or free space. Use a full raw image if those matter.

## Required future migration implementation

A new vault generation must use a new random DEK, fresh independent
wrappers and nonce domains. Authenticate and re-encrypt legacy files,
catalog, volume root, maps and data records using the correct current
format; handle the journal explicitly. Stage on separate media,
authenticate the destination and compare plaintext content with the
source before activation. Preserve the old media until both unlock and
recovery have been independently verified. Exact crash recovery,
transaction ordering and rollback policies remain to be implemented.
Do not claim re-encryption protects old copies of the original wrapper
or ciphertext.

## Test evidence

The Python regression tests use opaque synthetic files and cover identical
copies, same-size changes, missing and extra records, pending journals,
missing metadata, same/nested paths and symlink refusal where supported.
They do not exercise the actual encryption format, a physical SD card,
or real power interruptions. Inspect CI output before reporting success.

See [device key migration](DEVICE_KEY_MIGRATION.md) and
[production acceptance](PRODUCTION_ACCEPTANCE.md).
