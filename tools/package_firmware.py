"""Package a pinned ESP32-S3 build for a GitHub firmware release."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import struct
import zipfile

# Board names as in tools/build_wsl.sh. `name` is VAULT_BOARD_NAME in
# firmware/main/vault_board.h; the application prints it at boot, so it is in
# the image. `absent` must not be set in the build's sdkconfig.h.
BOARDS = {
    'waveshare-s3-lcd-147': dict(
        name='Waveshare ESP32-S3-LCD-1.47', archive='esp32-vault', psram='8 MB octal',
        required=('CONFIG_VAULT_BOARD_WAVESHARE_S3_LCD_147 1', 'CONFIG_SPIRAM_MODE_OCT 1'),
        absent='CONFIG_VAULT_BOARD_TDONGLE_S3 1',
        intro='For the Waveshare ESP32-S3-LCD-1.47 USB stick with 16 MB flash and 8 MB octal PSRAM.',
        boot_mode='Hold BOOT, tap RESET, then release BOOT.',
        restart='After flashing, release BOOT and tap RESET if the board stays in download mode.',
        limits='''The measured 64 GB mount workload improved from
about 124 seconds to 30 seconds after virtual-filesystem recreation; mounting
is still not instantaneous. '''),
    'tdongle-s3': dict(
        name='LILYGO T-Dongle-S3', archive='esp32-vault-tdongle-s3', psram='none',
        required=('CONFIG_VAULT_BOARD_TDONGLE_S3 1',),
        absent='CONFIG_SPIRAM 1',
        intro='For the LILYGO T-Dongle-S3 (original model with the 0.96" screen), 16 MB flash and no PSRAM.',
        boot_mode='Unplug the dongle, then hold its BOOT button while plugging it in.',
        restart='After flashing, unplug the dongle and plug it back in without holding BOOT.',
        limits='''This board has no PSRAM, so its
write cache is small and large copies are slower. On one unit a new 30 GB drive
took 10 to 30 seconds to appear. docs/T_DONGLE_S3.md lists this board's limits.
'''),
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    parser.add_argument('--commit', required=True)
    parser.add_argument('--board', required=True, choices=BOARDS, help='The board this build is for')
    args = parser.parse_args()
    board = BOARDS[args.board]
    root = Path(__file__).resolve().parents[1]
    version = re.search(r'set\(PROJECT_VER "([0-9]+\.[0-9]+\.[0-9]+)"\)',
                        (root / 'firmware/CMakeLists.txt').read_text()).group(1)
    if not re.fullmatch(r'[0-9a-f]{40}', args.commit):
        parser.error('--commit must be a full Git commit SHA')
    app = (args.build_dir / 'esp32_vault.bin').read_bytes()
    assert app[0] == 0xe9 and struct.unpack_from('<I', app, 32)[0] == 0xabcd5432
    assert app[48:80].split(b'\0')[0].decode() == version, 'Image version mismatch'
    assert app[80:112].split(b'\0')[0] == b'esp32_vault', 'Unexpected application'
    idf = app[144:176].split(b'\0')[0].decode()
    assert idf.startswith('v5.5.5'), 'Unexpected ESP-IDF version'
    config = (args.build_dir / 'config/sdkconfig.h').read_text()
    settings = {line.removeprefix('#define ').strip() for line in config.splitlines()}
    others = [other['name'] for key, other in BOARDS.items() if key != args.board]
    if (board['name'].encode() not in app or any(name.encode() in app for name in others)
            or not settings.issuperset(board['required']) or board['absent'] in settings):
        parser.error(f'this build is not for the {board["name"]} (--board {args.board})')
    for required in ('CONFIG_IDF_TARGET_ESP32S3 1', 'CONFIG_ESPTOOLPY_FLASHSIZE_16MB 1',
                     'CONFIG_FATFS_USE_FASTSEEK 1', 'CONFIG_PARTITION_TABLE_OFFSET 0x8000'):
        assert required in settings, f'Missing build configuration: {required}'
    args.output.mkdir(parents=True, exist_ok=False)
    for name, source in {
        'esp32_vault.bin': 'esp32_vault.bin',
        'bootloader.bin': 'bootloader/bootloader.bin',
        'partition-table.bin': 'partition_table/partition-table.bin',
    }.items():
        shutil.copyfile(args.build_dir / source, args.output / name)
    info = dict(version=version, board=board['name'], source_commit=args.commit, esp_idf=idf,
                target='esp32s3', flash_bytes=16 * 1024 * 1024,
                psram=board['psram'], application_bytes=len(app),
                offsets={'bootloader.bin': '0x0', 'partition-table.bin': '0x8000',
                         'esp32_vault.bin': '0x10000'})
    (args.output / 'build-info.json').write_text(json.dumps(info, indent=2) + '\n')
    (args.output / 'FLASHING.md').write_text(f'''# ESP32 Vault v{version}

{board['intro']}
Do not flash it to another board.
Source commit: {args.commit}. ESP-IDF: {idf}.

## Prepare

Safely eject the virtual drive first. {board['boot_mode']}
Find the board's download-mode port (it can differ from the normal CDC port).
Replace COMx below with that port; Linux/macOS users use the appropriate device path.

```sh
python -m pip install esptool
```

## Update an existing vault

From this package directory, write only the application. These commands preserve
the existing bootloader, partition table, NVS settings and SD-card contents.

```sh
python -m esptool --chip esp32s3 --port COMx --baud 460800 write-flash 0x10000 esp32_vault.bin
python -m esptool --chip esp32s3 --port COMx verify-flash 0x10000 esp32_vault.bin
```

## Fresh installation

```sh
python -m esptool --chip esp32s3 --port COMx --baud 460800 write-flash --flash-mode dio --flash-size 16MB --flash-freq 80m 0x0 bootloader.bin 0x8000 partition-table.bin 0x10000 esp32_vault.bin
```

No erase-flash step is needed. These images contain no NVS/settings partition.
{board['restart']}
Unlock through the local web portal and explicitly enable/reconnect the USB drive.
CDC status reports {version.rsplit(".", 1)[0]}; the application image version is {version}.

## Existing filesystem geometry

Firmware updates do not convert existing 4 KiB-cluster FAT32 volumes. Newly
created virtual volumes >=4 GiB use 32 KiB clusters. Changing an existing
volume requires a verified backup, recreation of the virtual filesystem, and
restoration. Do not reformat the physical SD card as an upgrade step.

## Limits

This is development firmware. {board['limits']}A 128 GB hardware test is not claimed. FAT32 retains
its individual-file size limit below 4 GiB. exFAT is not supported by this release.
Always safely eject before unplugging: acknowledged writes can remain in RAM.
See docs/VALIDATION.md and docs/THREAT_MODEL.md in the source repository.

## Integrity

SHA256SUMS lists SHA-256 hashes. On Windows, use Get-FileHash -Algorithm SHA256;
on Linux, use sha256sum -c SHA256SUMS. The ZIP includes its own payload checksum list.
''', encoding='utf-8')
    payload = sorted(args.output.iterdir())
    def checksum(paths):
        return ''.join(f'{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.name}\n' for p in paths)
    sums = args.output / 'SHA256SUMS'
    sums.write_text(checksum(payload), encoding='ascii')
    folder = f'{board["archive"]}-v{version}'
    archive = args.output / f'{folder}.zip'
    with zipfile.ZipFile(archive, 'w', zipfile.ZIP_DEFLATED) as package:
        for p in payload + [sums]:
            package.write(p, f'{folder}/{p.name}')
    sums.write_text(checksum(payload + [archive]), encoding='ascii')
    # Both boards' packages hold files with the same names. When they go into
    # one release, attach the second one as its ZIP with this checksum file.
    (args.output / f'{archive.name}.sha256').write_text(checksum([archive]), encoding='ascii')
    print(f'Packaged v{version} for {board["name"]}: {len(app):,} application bytes, {len(payload) + 3} assets')


if __name__ == '__main__':
    main()
