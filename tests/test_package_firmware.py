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


def make_build(folder, version=VERSION):
    """The files the packager reads, with an ESP-IDF application header."""
    app = bytearray(4096)
    app[0] = 0xe9
    struct.pack_into('<I', app, 32, 0xabcd5432)
    for offset, text in ((48, version), (80, 'esp32_vault'), (144, 'v5.5.5')):
        app[offset:offset + len(text)] = text.encode()
    config = ['CONFIG_IDF_TARGET_ESP32S3', 'CONFIG_SPIRAM_MODE_OCT',
              'CONFIG_ESPTOOLPY_FLASHSIZE_16MB', 'CONFIG_FATFS_USE_FASTSEEK']
    for name, data in (('esp32_vault.bin', bytes(app)),
                       ('bootloader/bootloader.bin', b'made-up bootloader'),
                       ('partition_table/partition-table.bin', b'made-up partition table'),
                       ('config/sdkconfig.h', ''.join(f'#define {key} 1\n' for key in config).encode())):
        path = folder / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
    return folder


def package(build, output, *options):
    return subprocess.run([sys.executable, str(ROOT / 'tools' / 'package_firmware.py'), '--build-dir', str(build),
                           '--output', str(output), '--commit', COMMIT, *options],
                          capture_output=True, text=True)


def check_sums(folder):
    """Check SHA256SUMS like `sha256sum -c`; return the names it lists."""
    names = []
    for line in (folder / 'SHA256SUMS').read_text(encoding='ascii').splitlines():
        digest, name = line.split('  ')
        assert hashlib.sha256((folder / name).read_bytes()).hexdigest() == digest, name
        names.append(name)
    return names


def test_package_contents_and_versions():
    with tempfile.TemporaryDirectory() as temp:
        temp = Path(temp)
        build = make_build(temp / 'build')
        result = package(build, temp / 'out')
        assert result.returncode == 0, result.stderr
        out = temp / 'out'
        guide = (out / 'FLASHING.md').read_text(encoding='utf-8')
        assert f'# ESP32 Vault v{VERSION}' in guide and f'version is {VERSION}.' in guide
        assert f'CDC status reports {".".join(VERSION.split(".")[:2])};' in guide
        info = json.loads((out / 'build-info.json').read_text(encoding='utf-8'))
        assert info['version'] == VERSION and info['source_commit'] == COMMIT
        archive = out / f'esp32-vault-v{VERSION}.zip'
        payload = {'esp32_vault.bin', 'bootloader.bin', 'partition-table.bin', 'build-info.json', 'FLASHING.md'}
        assert set(check_sums(out)) == payload | {archive.name}
        # The ZIP carries its own list for its own files.
        with zipfile.ZipFile(archive) as packed:
            packed.extractall(temp / 'unpacked')
        inside = temp / 'unpacked' / f'esp32-vault-v{VERSION}'
        assert set(check_sums(inside)) == payload
        assert (inside / 'esp32_vault.bin').read_bytes() == (build / 'esp32_vault.bin').read_bytes()


def test_build_of_another_version_is_refused():
    with tempfile.TemporaryDirectory() as temp:
        temp = Path(temp)
        result = package(make_build(temp / 'build', version='0.0.1'), temp / 'out')
        assert result.returncode != 0 and 'Image version mismatch' in result.stderr
        assert not (temp / 'out').exists()


def test_cdc_status_reports_the_project_version():
    """GET_STATUS carries major and minor as one u16; it is typed by hand."""
    source = (ROOT / 'firmware' / 'main' / 'cdc_protocol.c').read_text(encoding='utf-8')
    reported = int(re.search(r'uint16_t fw_ver = (0x[0-9a-fA-F]{4});', source).group(1), 16)
    major, minor = map(int, VERSION.split('.')[:2])
    assert reported == major << 8 | minor, \
        f'cdc_protocol.c reports {reported >> 8}.{reported & 255}, PROJECT_VER is {VERSION}'
