"""Package a made-up build folder and check what a release would carry."""
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
COMMIT = '0123456789abcdef0123456789abcdef01234567'
VERSION = re.search(r'set\(PROJECT_VER "([0-9.]+)"\)',
                    (ROOT / 'firmware' / 'CMakeLists.txt').read_text(encoding='utf-8')).group(1)


# What each board's build puts in config/sdkconfig.h and in the application.
WAVESHARE = ('waveshare-s3-lcd-147', 'Waveshare ESP32-S3-LCD-1.47', f'esp32-vault-v{VERSION}',
             ['CONFIG_VAULT_BOARD_WAVESHARE_S3_LCD_147', 'CONFIG_SPIRAM', 'CONFIG_SPIRAM_MODE_OCT'])
TDONGLE = ('tdongle-s3', 'LILYGO T-Dongle-S3', f'esp32-vault-tdongle-s3-v{VERSION}',
           ['CONFIG_VAULT_BOARD_TDONGLE_S3'])


def make_build(folder, board, version=VERSION, table='0x8000'):
    """The files the packager reads, with an ESP-IDF application header."""
    _, board_name, _, board_config = board
    app = bytearray(4096)
    app[0] = 0xe9
    struct.pack_into('<I', app, 32, 0xabcd5432)
    for offset, text in ((48, version), (80, 'esp32_vault'), (144, 'v5.5.5'), (1024, board_name)):
        app[offset:offset + len(text)] = text.encode()
    config = ['CONFIG_IDF_TARGET_ESP32S3', 'CONFIG_ESPTOOLPY_FLASHSIZE_16MB',
              'CONFIG_FATFS_USE_FASTSEEK', *board_config]
    for name, data in (('esp32_vault.bin', bytes(app)),
                       ('bootloader/bootloader.bin', b'made-up bootloader'),
                       ('partition_table/partition-table.bin', b'made-up partition table'),
                       ('config/sdkconfig.h', (''.join(f'#define {key} 1\n' for key in config)
                                               + f'#define CONFIG_PARTITION_TABLE_OFFSET {table}\n').encode())):
        path = folder / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
    return folder


def package(build, output, board):
    return subprocess.run([sys.executable, str(ROOT / 'tools' / 'package_firmware.py'), '--build-dir', str(build),
                           '--output', str(output), '--commit', COMMIT, '--board', board[0]],
                          capture_output=True, text=True)


def check_sums(folder, sums='SHA256SUMS'):
    """Check a checksum file like `sha256sum -c`; return the names it lists."""
    names = []
    for line in (folder / sums).read_text(encoding='ascii').splitlines():
        digest, name = line.split('  ')
        assert hashlib.sha256((folder / name).read_bytes()).hexdigest() == digest, name
        names.append(name)
    return names


def test_package_contents_for_both_boards():
    for board, other in ((WAVESHARE, TDONGLE), (TDONGLE, WAVESHARE)):
        _, name, folder, _ = board
        with tempfile.TemporaryDirectory() as temp:
            temp = Path(temp)
            build, out = make_build(temp / 'build', board), temp / 'out'
            result = package(build, out, board)
            assert result.returncode == 0, result.stderr
            guide = (out / 'FLASHING.md').read_text(encoding='utf-8')
            assert f'# ESP32 Vault v{VERSION}' in guide and f'version is {VERSION}.' in guide
            assert f'CDC status reports {".".join(VERSION.split(".")[:2])};' in guide
            assert name in guide and other[1] not in guide
            info = json.loads((out / 'build-info.json').read_text(encoding='utf-8'))
            assert info['version'] == VERSION and info['source_commit'] == COMMIT
            assert info['board'] == name and info['psram'] == ('8 MB octal' if board is WAVESHARE else 'none')
            archive = out / f'{folder}.zip'
            payload = {'esp32_vault.bin', 'bootloader.bin', 'partition-table.bin', 'build-info.json', 'FLASHING.md'}
            assert set(check_sums(out)) == payload | {archive.name}
            assert check_sums(out, f'{archive.name}.sha256') == [archive.name]
            # The ZIP carries its own list for its own files.
            with zipfile.ZipFile(archive) as packed:
                packed.extractall(temp / 'unpacked')
            inside = temp / 'unpacked' / folder
            assert set(check_sums(inside)) == payload
            assert (inside / 'esp32_vault.bin').read_bytes() == (build / 'esp32_vault.bin').read_bytes()


def test_build_for_the_other_board_is_refused():
    def refused(build, board):
        result = package(build, build.parent / 'out', board)
        assert result.returncode != 0 and f'not for the {board[1]}' in result.stderr, result.stderr
        assert not (build.parent / 'out').exists()

    for board, other in ((WAVESHARE, TDONGLE), (TDONGLE, WAVESHARE)):
        with tempfile.TemporaryDirectory() as temp:
            build = make_build(Path(temp) / 'build', other)
            refused(build, board)
            # A config file left over from the right board doesn't help.
            right = make_build(Path(temp) / 'right', board)
            (build / 'config' / 'sdkconfig.h').write_bytes((right / 'config' / 'sdkconfig.h').read_bytes())
            refused(build, board)
    # The T-Dongle-S3 has no PSRAM, so its build must not turn PSRAM on.
    with tempfile.TemporaryDirectory() as temp:
        refused(make_build(Path(temp) / 'build', (*TDONGLE[:3], TDONGLE[3] + ['CONFIG_SPIRAM'])), TDONGLE)


def test_build_of_another_version_is_refused():
    with tempfile.TemporaryDirectory() as temp:
        temp = Path(temp)
        result = package(make_build(temp / 'build', WAVESHARE, version='0.0.1'), temp / 'out', WAVESHARE)
        assert result.returncode != 0 and 'Image version mismatch' in result.stderr
        assert not (temp / 'out').exists()


def test_a_two_slot_build_is_refused():
    """Its images belong at other addresses than the flashing guide names."""
    with tempfile.TemporaryDirectory() as temp:
        temp = Path(temp)
        result = package(make_build(temp / 'build', TDONGLE, table='0x10000'), temp / 'out', TDONGLE)
        assert result.returncode != 0 and 'PARTITION_TABLE_OFFSET 0x8000' in result.stderr
        assert not (temp / 'out').exists()


def test_cdc_status_reports_the_project_version():
    """GET_STATUS carries major and minor as one u16; it is typed by hand."""
    source = (ROOT / 'firmware' / 'main' / 'cdc_protocol.c').read_text(encoding='utf-8')
    reported = int(re.search(r'uint16_t fw_ver = (0x[0-9a-fA-F]{4});', source).group(1), 16)
    major, minor = map(int, VERSION.split('.')[:2])
    assert reported == major << 8 | minor, \
        f'cdc_protocol.c reports {reported >> 8}.{reported & 255}, PROJECT_VER is {VERSION}'
