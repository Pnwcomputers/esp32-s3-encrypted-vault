# Getting the best speed and stability

What limits the vault's speed, how to set a drive up so it runs as fast as the
hardware allows, and how to check that it does. Background on each mechanism is
in [USB_DRIVE.md](USB_DRIVE.md).

## What limits speed

| Limit | Size | Can it be changed? |
|-------|------|--------------------|
| USB link | The ESP32-S3 is USB Full-Speed only: 12 Mbit/s on the wire, so roughly 1 MB/s of file data at best | No. It is the chip's USB interface. |
| Mount time in Explorer | Windows reads part of the drive's file table (FAT) over that link before it shows the drive | Yes: larger clusters make the FAT smaller (below). |
| Reading the card and decrypting | About 12 MB/s on the Waveshare board (measurement below) | Already about ten times faster than the USB link. |
| Writes | Each commit is encrypted and journaled | Partly: see "Use" below. |

The device side is not the bottleneck for reads. The practical gains are a
short mount, and not losing time to retries, fallbacks or recovery.

## Recommended setup

### Board and firmware

- Use the Waveshare ESP32-S3-LCD-1.47 with its 8 MB PSRAM. The read-ahead window
  is 128 KiB there against 16 KiB on a board without PSRAM.
- Build from current `main` with the shipped `sdkconfig.defaults` (240 MHz CPU,
  `-O2`, QIO flash, 8 KiB MSC buffer, FAT fast-seek). `sdkconfig.defaults` does
  not override an existing `firmware/sdkconfig`: delete that file before
  building, or you keep the old, slower settings.
- An app-only update (`0x10000`) keeps the settings and the drive. After
  flashing a board that was put into download mode with the BOOT button, unplug
  and replug it; a flashing tool's normal reset leaves it in download mode.

### microSD card

- Format the physical card as FAT32 (not exFAT or NTFS).
- Create the USB drive on a freshly formatted card. Each 64 MiB backing file is
  allocated in one piece while free space is contiguous; on a card that has had
  many files written and deleted, backing files can be fragmented and seeks get
  slower.
- Use a card that supports the 40 MHz high-speed bus. The firmware tries 40 MHz
  and falls back to 20 MHz; the boot log says which one it got.

### The USB drive volume (cluster size)

This has the largest effect on how long Explorer takes to show the drive.

- A volume of 4 GiB or more created by current firmware uses 32 KiB clusters and
  a 4 KiB-aligned layout.
- A volume created by older firmware keeps its 4 KiB clusters. On a 64 GB card
  that is a FAT of about 59 MB, which Windows reads in part at every mount over
  a link that carries about 1 MB/s. Updating the firmware does not convert it.

Check what a drive has (works locked or unlocked, changes nothing):

```sh
python tools/usb_diagnostics.py --port COM7
```

While the drive is enabled, `cluster=32768` and `aligned=1` is the fast layout.
`cluster=4096` with a large `fat_kib` is the old one.

#### Moving an old volume to the fast layout

There is no in-place conversion. The volume has to be created again, which
erases what is on it. **This procedure has not yet been tested on hardware; try
it on a spare card first and keep the backup until the new drive is verified.**

1. Enable the drive and copy everything off it to the computer. Check the copy.
2. Eject the drive in Windows, lock the vault, and unplug the device.
3. Put the microSD in a card reader. In its `vault` folder delete only the USB
   drive's files: `usb-drive.hdr`, `usb-drive.hdr.bak`, `usb-drive.txn` (if
   present) and every `usb-NNNNN.enc`. Leave everything else in place; the other
   files hold the vault's credentials and the phone/desktop file area.
4. Put the card back, unlock, and press **Enable SD card drive**. A new volume
   is created with the current layout.
5. Run the diagnostics command again to confirm `cluster=32768 aligned=1`, then
   copy the files back.

Do not use Windows' "format" on the vault drive as a shortcut for this. It also
erases the files, it does not give the firmware's 4 KiB-aligned layout, and it
has not been tested with the vault's recovery path.

## Use

- Always **Eject** in Windows before locking or unplugging. Up to about one
  second of writes (at most 512 KiB) is still in RAM; an eject commits it, and a
  clean eject means the next unlock has no journal to replay.
- Tick **Read-only (write block)** when the computer only needs to read. A clean
  read-only session skips the write cache (about 1.5 MiB) and cannot leave
  uncommitted data behind.
- Keep files small. The drive is meant for documents, keys and configs, not
  media or backups; the USB link sets the pace for anything large.
- Copy many small files as one archive where possible. Each file costs FAT and
  directory writes on top of its data.
- Plug the device straight into the computer or a powered hub. A drop in supply
  voltage during a card write is the most likely cause of a lost write.
- The Wi-Fi access point uses channel 1 by default. If the portal is slow to
  load where channel 1 is crowded, pick another channel in Device settings.

## Checking a drive

Run the diagnostics for the length of a copy:

```sh
python tools/usb_diagnostics.py --port COM7 --seconds 60
```

| Field | Healthy value |
|-------|---------------|
| `errors`, `error` | `0` |
| `stage` | `none` |
| `rd_kib` / `rd_ms` | Several MB/s device-side (KiB divided by seconds) |
| `waits`, `wait_ms` | Small next to `wr_ms`; large means commits are the bottleneck |
| `max_commit_ms` | Tens of milliseconds for small writes |
| `ahead_hits` | Near `rd_kib / 4` on a large sequential copy off the drive |
| `heap_int` | Tens of KB free with the drive enabled |
| `heap_psram` | Several MB free |

## Reference measurement

Waveshare ESP32-S3-LCD-1.47 (chip revision v0.2, 8 MB PSRAM), firmware `main`
at 8550670, Windows 11, 2026-12-13. An older volume on a 64 GB card:
`cluster=4096 fat_kib=59150 aligned=0`, 4 segments written.

| Measure | Result |
|---------|--------|
| Reads during mount and browsing | 1,897 reads, 14,994 KiB in 1,190 ms device-side (about 12.6 MB/s) |
| One small write | 4 KiB committed in 39 ms (encrypt 6, journal 16, apply 15) |
| Errors | 0 |
| Free internal RAM, drive enabled | about 72 KB (largest block 31 KB) |
| Free PSRAM, drive enabled | about 6.0 MB |

Explorer's time to show the drive and the PC-side copy rate were not timed in
this run. The same card with a 32 KiB-cluster volume has not been measured yet;
add both to [VALIDATION.md](VALIDATION.md) when they are.
