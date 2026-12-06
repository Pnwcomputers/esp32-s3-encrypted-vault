# SD card access from the USB host

The microSD card supplies the storage. The ESP32 supplies USB Mass Storage,
credential checks and encryption; user files are not stored in its internal flash.
USB CDC remains available as a second interface for status/legacy tooling.

## Use

1. Unlock through the phone page at `http://192.168.4.1`.
2. On first use, press **Enable SD card drive**. This creates a FAT32 volume
   using approximately 97% of the card's currently free space. The difference
   covers authenticated block records, allocation maps, filesystem overhead and
   working space. Existing phone/client files are preserved. No physical SD
   reformat is performed. The volume has a 2 TiB implementation ceiling.
3. Open **ESP32 VAULT** in File Explorer and use normal file/folder operations.
   The host sees plaintext while unlocked; the SD backing files are encrypted.
   FAT32 limits an individual file to less than 4 GiB.
   Newly created volumes of at least 4 GiB use 32 KiB clusters to reduce FAT
   size and Windows mount-time reads. Older volumes keep their stored geometry;
   updating firmware does not convert an existing 4 KiB-cluster volume.
4. Right-click the drive in Windows and choose **Eject**, then lock through the
   phone page. Automatic locking waits while the USB drive is exported, because
   Windows can retain filesystem writes in its cache. Read/write activity also
   counts as activity. Eject resumes the configured idle-lock behavior.
5. Unlocking never exposes the drive by itself: press **Enable SD card drive**
   (or **Reconnect SD card drive** for an existing volume) each time. Until then
   the host sees no medium. Windows may require reconnecting the USB cable if it
   removed the entire USB device.

While locked the MSC device reports no medium and rejects block reads/writes.
It does not expose ciphertext as a mountable disk. Never accept a Windows format
prompt as a troubleshooting shortcut; it would replace the logical filesystem.

The older phone/desktop file area is separate. After eject, existing files can
be downloaded/deleted there. Once USB-drive capacity is assigned, new uploads to
that older area are disabled so they cannot consume capacity promised to the
host. Add new files through File Explorer. The physical SD backing filesystem
must not be modified externally.

## Read-only mode (write block)

Tick **Read-only (write block)** before pressing **Enable/Reconnect SD card
drive** to give the computer read access only. To make it the default, turn on
**Write-block the SD card drive by default** in Device settings. The tick box on
the drive card still decides each connection. The firmware then:

- reports the medium as write-protected (MODE SENSE), so Windows mounts it
  read-only and refuses to create, change, rename or delete files;
- rejects every WRITE command with DATA PROTECT before it reaches the write
  cache. Refused writes are not counted as device errors;
- keeps the write block if the host ejects and reloads the medium.

The mode can't change while the drive is connected. Eject it in Windows, then
reconnect with the other setting. Read-only applies to the USB drive only. If
an earlier session left a committed journal (for example, power was lost during
a write), opening the drive still replays it so the volume is consistent. That
only completes writes made before; it never adds new host data. The setting is
stored with the other device settings. Settings saved by older firmware load
with the write block off, and firmware older than this change ignores the
newer saved settings and uses its defaults.

`POST /api/usb/connect` accepts an optional body `{"read_only": true}`; without
one it uses the saved default. `/api/status` reports `usb_drive_read_only`.

## Storage layout

`/sdcard/vault/usb-drive.hdr` contains an authenticated encrypted volume root:
geometry and a bitmap of created backing segments. The FAT32 filesystem is a
logical block device; its initial boot sectors, FATs and root directory are
synthesized until written. Each segment covers 64 MiB of logical space and uses
`usb-NNNNN.enc` on the SD card. Segment files remain below FAT32's file-size
limit. Blocks and segment allocation maps use AES-256-GCM with fresh random
96-bit IVs and 128-bit tags. AAD binds volume UUID, segment and block number;
the allocation map has a separate reserved block identity.

Authenticated allocation maps distinguish an untouched block from a missing or
corrupted stored block. Untouched blocks return the initial FAT32 contents;
missing or corrupt allocated data returns an I/O error and closes the medium.
Session keys, decrypted roots/maps and the plaintext caches are erased on
locking/eject. Credential rotation keeps the same data key, preserving drive
contents.

### Write cache

Host writes land in a RAM write cache (128 × 4 KB blocks in PSRAM) and are
acknowledged immediately. The cache is committed to the card when:

- the host has not written for ~1 second,
- the host sends SYNCHRONIZE CACHE or ejects the drive,
- the vault is locked, or
- the cache is full (that write waits for the commit).

**Up to ~1 second of writes (at most 512 KB) are held in RAM before they reach the card. Pulling the stick (which also cuts its power) without ejecting can lose
those writes**, the same as yanking an ordinary flash drive mid-copy. Always use
**Eject** first. Data that was committed is never affected.

### Journal

Each commit first writes one authenticated redo transaction (`VLTTXN3`) to
`usb-drive.txn` covering every cached block plus the updated allocation maps
and volume root, fsyncs it, then updates the segment files (and the root only
when a new segment was created), then removes the journal. A complete journal
replays on the next unlock, including after an interrupted primary-header
update. Single-block `VLTTXN2` journals left by older firmware still replay.
Incomplete transaction `.tmp` files are not replayed. Corrupt committed
transactions fail closed. No automatic reformat occurs on any read/auth error.

This improves logical write recovery; it does not guarantee the physical SD's
FAT metadata or controller behavior across arbitrary power loss. The format has
no anti-replay counter. Restoring an older valid card image can restore older
data. Capacity is calculated at creation, not expanded automatically after
deleting old phone/client files. Speed is still lower than a native SD reader
because every block is encrypted and each commit is journaled.

### SD I/O path

The ESP32-S3 SD host cannot DMA to or from PSRAM. ESP-IDF therefore splits any
SD transfer whose buffer is in PSRAM into one 512-byte command per sector. The
drive's caches live in PSRAM, so every SD read and write goes through one
internal, DMA-capable staging buffer (32 KiB, falling back to 16 or 8 KiB if
internal RAM is short; the boot log reports the size). Writes are issued in
sector-aligned chunks, so FatFs moves whole sectors with multi-sector commands:

- the journal and root are written sequentially in full staging-buffer chunks;
- segment updates write each run of consecutive records (a map and/or adjacent
  blocks) as one span, not record by record;
- sequential reads of written blocks fetch up to seven consecutive records in one
  SD read (read-ahead). Staged records are discarded whenever the backing files
  change. Whole-block reads decrypt straight into the USB buffer.

TinyUSB has one 8 KiB buffer per MSC interface. It calls the read callback, sends
the result, and only after the host has taken it asks for the next chunk. A
synchronous read therefore adds the SD read and decryption to every chunk's USB
time instead of overlapping them. **USB read-ahead** fixes that: on the second
consecutive block read, a `usb_drive_ahead` task starts decrypting the following
blocks into a RAM window (32 blocks = 128 KiB in PSRAM on the Waveshare board,
4 blocks = 16 KiB of internal RAM on the T-Dongle-S3, set by
`CONFIG_VAULT_DRIVE_PREFETCH_BLOCKS`; 0 turns it off). It takes the drive's I/O
lock one block at a time, so a host read never waits more than one block for it.
While the host receives one chunk, the next is decrypted; its callback just copies
it. Random access stops read-ahead, and so does any write. It only runs while
both write caches are empty, so the window can never hold data older than a
cached write. Without PSRAM the window is only allocated if at least 48 KiB of
internal RAM would remain free; otherwise reads stay synchronous and the log
says so.

The drive keys one AES-GCM context per session instead of re-keying for every
block. A new segment file is extended to its full size (about 64.4 MiB) the first
time it is written, while free card space is still contiguous. Before this,
segment files grew one flush at a time between journal files and could split
into more fragments than FAT fast-seek can map. Existing segment files keep
their current layout. Unwritten record slots in a preallocated segment hold
whatever the card had there before (often zeros); the authenticated map never
treats them as data.

Firmware defaults enable FAT fast-seek for read-only backing files, a 240 MHz
CPU clock (GHASH runs in software on this chip), an 8 KiB TinyUSB MSC buffer
(two blocks per USB callback), `-O2` compiler optimization instead of ESP-IDF's
debug-oriented `-Og` default, and quad-I/O (QIO) flash instead of dual-I/O, so
code fetched from flash after an instruction-cache miss arrives twice as fast.
(The image header still says `dio`; ESP-IDF's bootloader switches the flash to
QIO.) Both settings leave more internal RAM free than before: about 5 KB on each
board in the ESP-IDF 5.5.5 build. `sdkconfig.defaults` only applies to options an
existing `firmware/sdkconfig` does not already set. To pick up these defaults,
delete `firmware/sdkconfig` and rebuild, or set `CONFIG_FATFS_USE_FASTSEEK=y`,
`CONFIG_FATFS_FAST_SEEK_BUFFER_SIZE=256`, `CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ_240=y`,
`CONFIG_TINYUSB_MSC_BUFSIZE=8192`, `CONFIG_COMPILER_OPTIMIZATION_PERF=y` and
`CONFIG_ESPTOOLPY_FLASHMODE_QIO=y` in menuconfig. The periodic
LCD update releases the runtime gate before waiting for the display.
USB reads/writes and explicit/idle cache flushes taking at least 250 ms log `Slow USB`
with the LBA, size and elapsed time (including waiting for the runtime gate).
Capture these logs while enabling the drive and opening it in Explorer when
investigating mount stalls. Flush messages report elapsed time and result;
they do not include time waiting for the runtime gate. These messages contain
no file contents or keys.

### USB diagnostics capture

The CDC command `02 GET_USB_DIAGNOSTICS` also returns transfer/error counters,
the first failing transfer's LBA, size and result, maximum transfer time, and
the retained storage failure stage (`map_io`, `map_auth`, `data_io`,
`data_auth`, `flush`, `cache_full_flush` or `background_flush`). It is available while locked and
while the drive is exported. It cannot respond while the shared runtime gate
or USB task is blocked, and counters reset on device restart. Collect before
resetting when possible:

```sh
python tools/usb_diagnostics.py --port COM14 --seconds 60
```

For a benchmark or issue report, redirect versioned JSON Lines to a **new** file
(install [pySerial](https://pyserial.readthedocs.io/en/stable/pyserial_api.html)
in your Python environment first if it is missing):

```sh
python tools/usb_diagnostics.py --port COM14 --seconds 60 --interval 1 --format jsonl > vault-usb-run-01.jsonl
```

Each record contains the schema ID `vault.usb_diagnostics.v1`, UTC timestamp,
sample number, host monotonic elapsed milliseconds, and typed device metrics.
The tool does not unlock, mount, write, or request file listings. Both formats
omit block addresses, serial-port names and raw firmware text; unknown metrics
are ignored and future stage names become `unknown`. These are not anonymous
logs: counters and timestamps still reveal when and how much the device was
used. Review the report before sharing it and use only expendable test files.

A failed request exits nonzero, leaves completed records readable, and prints
the reason and next step to stderr instead of mixing them into the capture.
A response timeout may reflect a busy device or wrong CDC port, not a diagnosis
of SD failure. No request is retried. Let an active copy finish before retrying
manually; verify the data-capable cable, firmware and CDC device if it persists.
Record wall-clock copy and safe-eject times separately. For throughput use
metric deltas between samples in the same boot, not accumulated totals from
different boots; discard the comparison if counters decreased or the elapsed
device time delta is zero.

For speed work, run it for the length of a large copy. `rd_kib`/`rd_ms` and
`wr_kib`/`wr_ms` give device-side throughput (KiB divided by seconds). `waits`
and `wait_ms` count how often and how long the host had to wait for a
background commit; if `wait_ms` is most of `wr_ms`, commits are the
bottleneck, and `encrypt_ms`, `journal_ms` and `apply_ms` show which part.
`cluster`, `fat_kib` and `aligned` describe the open volume. `ahead_kib` is the
read-ahead window (0 until the first sequential read), `ahead_decrypted` the
blocks decrypted ahead and `ahead_hits` the host reads served from them. On a
large sequential copy off the drive, `ahead_hits` should be close to
`rd_kib / 4`; if it stays near zero, read-ahead is not engaging.

The first write to a new 64 MiB segment allocates that whole file once, a short
pause on top of the flush. Throughput after these changes has not yet been
measured on hardware. Record new timings in VALIDATION.md.

## USB integration

The pinned esp_tinyusb 2.4.0 descriptors provide CDC + MSC. Its default physical
storage adapter is deliberately excluded in the application CMake file, and
`vault_msc.c` supplies the callbacks/ownership hooks. Configuration fails if
the expected pinned component source layout changes. The physical SD remains
mounted only inside the application; MSC never receives raw physical SD sectors.
All web, CDC, MSC and idle-lock operations share the runtime gate. Legacy file
operations, settings changes, restart and manual locking are blocked until USB
eject. Status polling and SCSI readiness polling do not extend an idle session.

The drive remains a development feature until real Windows create/read/write,
eject, unlock/remount and power-cycle tests have passed. See VALIDATION.md for
the current evidence.

### FAT32, exFAT & mount timing

There are two filesystems. The physical microSD holds ciphertext backing files.
ESP-IDF 5.5.5 builds its FatFs layer with `FF_FS_EXFAT=0`, so keep the card FAT32
for this firmware. The inner USB volume is what Explorer, macOS or Linux sees.
The firmware creates FAT32 boot sectors and FSInfo for a new image. Its USB
read and write callbacks work with logical sectors.

Microsoft's exFAT format uses an allocation bitmap and can represent a
contiguous file without a FAT chain. It is worth testing on the **inner volume**
if files of 4 GiB or more are required, or if metadata activity dominates a
measured workload. Its mount-time benefit and compatibility with the vault's
recovery tooling need validation. Formatting that volume erases its files.
Keep the existing default and use a separate test image or spare card for any
exFAT trial. See the [exFAT specification](https://learn.microsoft.com/en-us/windows/win32/fileio/exfat-specification)
and [ESP-IDF 5.5.5 FatFs configuration](https://github.com/espressif/esp-idf/blob/v5.5.5/components/fatfs/src/ffconf.h).

A clean image now allocates the write cache on its first nonempty write. Clean
read-only sessions avoid the approximately 1.5 MiB write working set. A pending
journal still requires recovery before export and can update encrypted backing
files even for a write-protected USB session. Write protection applies to the
host writes. It is not a physical microSD write blocker.

Espressif specifies a 12 Mbit/s USB Full-Speed line rate for the ESP32-S3.
USB framing and protocol overhead leave less than the equivalent 1.5 MB/s
for file data before encryption, SD reads, and journal commits enter the
picture. The RAM cache helps absorb short write bursts. Sustained write speed
must include the time needed to commit the cache to the card.
[Espressif USB Host & Device guide](https://docs.espressif.com/projects/esp-iot-solution/en/release-v2.0/esp-iot-solution-en-master.pdf)

#### Compare on the board

1. Use the same board, USB port, microSD model, OS, and firmware configuration.
   Record the reported SD link clock at boot and DMA staging size at USB export.
2. Time PIN submit to key unwrap, index load, and image open from the firmware
   log. Separately time image open to volume visibility on the computer.
   Compare clean ejects separately from mounts that replay an interrupted write.
3. Measure sequential file copy and many-small-file copy. Use a fresh dataset
   for each cold read or control the host cache. For writes record both copy
   completion and safe-eject completion. Use data well above the 512 KiB
   plaintext cache and check hashes of copied files.
4. Compare FAT32 and any experimental exFAT run on disposable inner volumes
   with the same workload and volume capacity. Record allocation unit sizes,
   keep runs below 4 GiB per file for a fair comparison, and separately test
   the exFAT large-file use case. Record median and slowest results, plus
   `Slow USB` and journal flush log entries.
