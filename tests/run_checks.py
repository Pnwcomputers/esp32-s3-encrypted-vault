"""Run Python regressions and real firmware storage/web logic using host adapters.

Requires gcc, OpenSSL development headers and libcjson (Linux). Does not validate
ESP-IDF drivers, mbedTLS acceleration, the radio, display, RMT or USB hardware.
"""
from pathlib import Path
import importlib.util
import subprocess
import tempfile
import sys
import argparse
import shutil
import os
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--python-only', action='store_true', help='Run portable desktop checks without Linux native dependencies')
args = parser.parse_args()
root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root))
sys.path.insert(0, str(root/'tests'))
for name in ('test_snapshot_preflight',
             'test_protocol', 'test_vault_client', 'test_protocol_extended',
             'test_client_integrity', 'test_usb_diagnostics', 'test_device_kdf_reference',
             'test_package_firmware', 'test_extract_vault_files', 'test_flash_layout'):
    spec = importlib.util.spec_from_file_location(name, root/'tests'/f'{name}.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    tests = [fn for key, fn in vars(module).items() if key.startswith('test_') and callable(fn)]
    for fn in tests:
        fn()
    print(f'{name}: {len(tests)} checks passed', flush=True)
if args.python_only:
    print('All Python checks passed. Native firmware checks were not requested.')
    sys.exit(0)
from test_device_kdf_reference import independent_gcrypt
independent_gcrypt()
with tempfile.TemporaryDirectory() as temp:
    target = Path(temp)/'host-test'
    host = root/'tests'/'host'
    main = root/'firmware'/'main'
    crypto_target = Path(temp)/'crypto-test'
    subprocess.run(['gcc', '-std=gnu11', '-g', '-fsanitize=address,undefined',
        '-Werror=implicit-function-declaration', '-I'+str(host/'crypto_mock'),
        '-I'+str(host/'include'), '-I'+str(main), str(host/'test_crypto_buffers.c'), '-Wno-deprecated-declarations', '-lcrypto',
        '-o', str(crypto_target)], check=True)
    subprocess.run([str(crypto_target)], check=True)
    # Same checks through the SHA-engine PBKDF2 path (ESP32-S3 build), with a
    # host model of the engine's digest-state save/restore.
    crypto_hw_target = Path(temp)/'crypto-test-sha-engine'
    subprocess.run(['gcc', '-std=gnu11', '-g', '-fsanitize=address,undefined',
        '-Werror=implicit-function-declaration', '-I'+str(host/'crypto_mock'),
        '-I'+str(host/'include'), '-I'+str(main), str(host/'test_crypto_buffers.c'), '-Wno-deprecated-declarations',
        '-DVAULT_KDF_HW_SHA=1', '-lcrypto', '-o', str(crypto_hw_target)], check=True)
    subprocess.run([str(crypto_hw_target)], check=True)
    subprocess.run(['gcc', '-std=gnu11', '-g', '-fsanitize=address,undefined',
        '-Werror=implicit-function-declaration', '-I'+str(host/'include'), '-I'+str(main),
        '-I'+str(host/'crypto_mock'), '-Wno-deprecated-declarations', '-DVAULT_MOUNT_POINT="'+temp+'"', str(host/'test_web_storage.c'),
        str(host/'support.c'), str(main/'vault_storage.c'), str(main/'vault_recovery.c'), str(main/'vault_config.c'),
        str(main/'vault_runtime.c'), str(main/'vault_drive.c'), str(main/'vault_msc.c'),
        '-DVAULT_DRIVE_MAX_SECTORS=262144', '-lcrypto', '-l:libcjson.so.1', '-o', str(target)], check=True)
    subprocess.run([str(target)], check=True)
    config_target = Path(temp)/'config-test'
    subprocess.run(['gcc', '-std=gnu11', '-g', '-fsanitize=address,undefined',
        '-Werror=implicit-function-declaration', '-I'+str(host/'include'), '-I'+str(main),
        str(host/'test_config_migration.c'), str(host/'support.c'), '-lcrypto', '-o', str(config_target)], check=True)
    subprocess.run([str(config_target)], check=True)
    # Recovery key: firmware C against the independent Python reference.
    recovery_root = Path(temp)/'recovery'
    recovery_root.mkdir()
    recovery_target = Path(temp)/'recovery-test'
    subprocess.run(['gcc', '-std=gnu11', '-g', '-fsanitize=address,undefined',
        '-Werror=implicit-function-declaration', '-I'+str(host/'crypto_mock'),
        '-I'+str(host/'include'), '-I'+str(main), '-DVAULT_MOUNT_POINT="'+str(recovery_root)+'"',
        str(host/'test_recovery.c'), str(host/'support.c'), str(main/'vault_recovery.c'),
        '-Wno-deprecated-declarations', '-lcrypto', '-o', str(recovery_target)], check=True)
    subprocess.run([str(recovery_target), 'selftest'], check=True)
    import recovery_reference as rk
    for secret in (bytes(16), bytes([255])*16, bytes(range(16)), *(os.urandom(16) for _ in range(50))):
        out = subprocess.run([str(recovery_target), 'encode', secret.hex()], check=True,
                             capture_output=True, text=True).stdout.strip()
        assert out == rk.encode(secret) and rk.decode(out) == secret, secret.hex()
    assert rk.encode(bytes(range(16))) == '000G4-0R40M-30E20-9185G-R38E1-W7P8Z'
    try:
        import cryptography  # noqa: F401
    except ImportError:
        print('cryptography unavailable: Python recovery-key unwrap cross-check skipped.')
    else:
        dek = os.urandom(32)
        code = subprocess.run([str(recovery_target), 'create', dek.hex()], check=True,
                              capture_output=True, text=True).stdout.strip()
        record_path = recovery_root/'vault'/'recovery.key'
        assert rk.unwrap(record_path.read_bytes(), code) == dek
        secret = os.urandom(16)
        record_path.write_bytes(rk.wrap(dek, secret))
        out = subprocess.run([str(recovery_target), 'unwrap', rk.encode(secret)], check=True,
                             capture_output=True, text=True).stdout.strip()
        assert out == dek.hex()
    print('Recovery key format matches the Python reference in both directions', flush=True)
    # Offline reader: files written by vault_storage.c, read by the desktop tool.
    card = Path(temp)/'card'
    card.mkdir()
    files_target = Path(temp)/'extract-files'
    subprocess.run(['gcc', '-std=gnu11', '-g', '-fsanitize=address,undefined',
        '-Werror=implicit-function-declaration', '-I'+str(host/'crypto_mock'),
        '-I'+str(host/'include'), '-I'+str(main), '-DVAULT_MOUNT_POINT="'+str(card)+'"',
        str(host/'test_extract_files.c'), str(host/'support.c'), str(main/'vault_storage.c'),
        str(main/'vault_recovery.c'), str(main/'vault_config.c'), str(main/'vault_runtime.c'),
        str(main/'vault_drive.c'), str(main/'vault_msc.c'), '-DVAULT_DRIVE_MAX_SECTORS=262144',
        '-Wno-deprecated-declarations', '-lcrypto', '-o', str(files_target)], check=True)
    try:
        import cryptography  # noqa: F401
    except ImportError:
        print('cryptography unavailable: offline file extraction check skipped.')
    else:
        import test_extract_vault_files
        work = Path(temp)/'extract'
        work.mkdir()
        test_extract_vault_files.round_trip(files_target, card, work)
        print('Offline file extraction checks passed (PIN, recovery key, wrong keys, changed and cut-off files, card unchanged)', flush=True)
    # Post-quantum Bluetooth unlock (VPQ1): firmware vault_pq.c + vendored
    # mlkem-native, checked against RFC 5869 and pyca/cryptography (OpenSSL's
    # independent ML-KEM-768) in both directions.
    mlkem = main.parent/'components'/'mlkem_native'
    pq_target = Path(temp)/'pq-test'
    subprocess.run(['gcc', '-std=gnu11', '-g', '-fsanitize=address,undefined',
        '-Werror=implicit-function-declaration', '-Wno-unused-function', '-Wno-deprecated-declarations',
        '-I'+str(host/'crypto_mock'), '-I'+str(host/'include'), '-I'+str(main),
        '-I'+str(mlkem/'include'), '-I'+str(mlkem), '-I'+str(mlkem/'mlkem'),
        str(host/'test_pq.c'), str(mlkem/'vault_mlkem.c'), '-lcrypto', '-o', str(pq_target)], check=True)
    subprocess.run([str(pq_target), 'selftest'], check=True)
    try:
        import pq_reference as pq
        pq.public_key(bytes(64))
    except Exception as exc:  # ImportError, or a backend without ML-KEM
        print(f'ML-KEM-capable cryptography unavailable ({exc.__class__.__name__}): '
              'install tests/requirements.txt; VPQ1 cross-check skipped.')
    else:
        def pq_run(*argv):
            return subprocess.run([str(pq_target), *argv], check=True, capture_output=True,
                                  text=True).stdout.strip()
        pins = ('1', '123456', 'pässwörd ✓', 'x' * 63)
        for i in range(24):
            seed = os.urandom(64)
            ek = bytes.fromhex(pq_run('keygen', seed.hex()))
            assert ek == pq.public_key(seed), 'FIPS 203 KeyGen differs from OpenSSL for one seed'
            pin, read_only = pins[i % len(pins)], bool(i % 2)
            request = pq.seal(ek, read_only, pin)
            assert pq_run('open', seed.hex(), request.hex()) == f'{int(read_only)} {pin}'
            sealed = bytes.fromhex(pq_run('seal', ek.hex(), str(int(read_only)), pin, os.urandom(32).hex()))
            assert pq.open_request(seed, sealed) == (read_only, pin)
            tampered = bytearray(request)
            tampered[os.urandom(1)[0] * len(tampered) // 256] ^= 0x80
            assert pq_run('open', seed.hex(), bytes(tampered).hex()).startswith('error')
        from cryptography.hazmat.primitives import hashes
        from cryptography.hazmat.primitives.kdf.hkdf import HKDF
        for salt_len, ikm_len, info_len, out_len in ((32, 32, 28, 44), (0, 22, 0, 42), (80, 80, 80, 82), (7, 1, 3, 255)):
            salt, ikm, info = os.urandom(salt_len), os.urandom(ikm_len), os.urandom(info_len)
            ref = HKDF(algorithm=hashes.SHA256(), length=out_len, salt=salt or None, info=info).derive(ikm)
            assert pq_run('hkdf', salt.hex(), ikm.hex(), info.hex(), str(out_len)) == ref.hex()
        print('Post-quantum unlock matches the OpenSSL ML-KEM reference in both directions', flush=True)
        # The Android app's PqUnlock.java (fragments, HKDF, AES-GCM) against
        # the firmware. Encapsulation comes from test_pq: the host JDK need
        # not have ML-KEM, and the app's BouncyCastle call is a thin adapter.
        if shutil.which('javac') and shutil.which('java'):
            classes = Path(temp)/'java'
            subprocess.run(['javac', '-d', str(classes),
                str(root/'android'/'app'/'src'/'main'/'java'/'com'/'pnwcomputers'/'vault'/'PqUnlock.java'),
                str(root/'tests'/'java'/'PqUnlockCheck.java')], check=True)
            java = ['java', '-cp', str(classes), 'com.pnwcomputers.vault.PqUnlockCheck', str(pq_target)]
            subprocess.run(java + ['selftest'], check=True)
            for i, pin in enumerate(pins):
                seed = os.urandom(64)
                ek = bytes.fromhex(pq_run('keygen', seed.hex()))
                request = subprocess.run(java + [ek.hex(), str(i % 2), pin], check=True,
                                         capture_output=True, text=True).stdout.strip()
                assert pq_run('open', seed.hex(), request) == f'{i % 2} {pin}'
                assert pq.open_request(seed, bytes.fromhex(request)) == (bool(i % 2), pin)
            print('Android app sealing opens in the firmware and the OpenSSL reference', flush=True)
        else:
            print('javac unavailable: Android PqUnlock check skipped.')
    disk_root = Path(temp)/'msc'
    disk_root.mkdir()
    disk_target = Path(temp)/'drive-test'
    subprocess.run(['gcc', '-std=gnu11', '-g', '-fsanitize=address,undefined',
        '-Werror=implicit-function-declaration', '-I'+str(host/'include'), '-I'+str(main),
        '-DVAULT_DRIVE_MAX_SECTORS=262144', '-DVAULT_DRIVE_TEST', '-DVAULT_DRIVE_CACHE_BLOCKS=8',
        '-I'+str(host/'crypto_mock'), '-Wno-deprecated-declarations', '-DVAULT_MOUNT_POINT="'+str(disk_root)+'"', str(host/'test_drive.c'),
        str(host/'support.c'), str(main/'vault_storage.c'), str(main/'vault_recovery.c'), str(main/'vault_config.c'),
        str(main/'vault_runtime.c'), str(main/'vault_msc.c'),
        '-lcrypto', '-o', str(disk_target)], check=True)
    subprocess.run([str(disk_target)], check=True)
    # Smallest staging buffer: one record per SD read (no read-ahead) and
    # every multi-record span split across several sector-aligned chunks.
    small_root = Path(temp)/'msc-small-stage'
    small_root.mkdir()
    small_target = Path(temp)/'drive-test-small-stage'
    subprocess.run(['gcc', '-std=gnu11', '-g', '-fsanitize=address,undefined',
        '-Werror=implicit-function-declaration', '-I'+str(host/'include'), '-I'+str(main),
        '-DVAULT_DRIVE_MAX_SECTORS=262144', '-DVAULT_DRIVE_TEST', '-DVAULT_DRIVE_CACHE_BLOCKS=8',
        '-DVAULT_DRIVE_STAGE_BYTES=8192', '-I'+str(host/'crypto_mock'), '-Wno-deprecated-declarations', '-DVAULT_MOUNT_POINT="'+str(small_root)+'"', str(host/'test_drive.c'),
        str(host/'support.c'), str(main/'vault_storage.c'), str(main/'vault_recovery.c'), str(main/'vault_config.c'),
        str(main/'vault_runtime.c'), str(main/'vault_msc.c'),
        '-lcrypto', '-o', str(small_target)], check=True)
    subprocess.run([str(small_target)], check=True)
    # Board without PSRAM (T-Dongle-S3 build): a 4-block write cache.
    nopsram_root = Path(temp)/'msc-4-block-cache'
    nopsram_root.mkdir()
    nopsram_target = Path(temp)/'drive-test-4-block-cache'
    subprocess.run(['gcc', '-std=gnu11', '-g', '-fsanitize=address,undefined',
        '-Werror=implicit-function-declaration', '-I'+str(host/'include'), '-I'+str(main),
        '-DVAULT_DRIVE_MAX_SECTORS=262144', '-DVAULT_DRIVE_TEST', '-DVAULT_DRIVE_CACHE_BLOCKS=4',
        '-DVAULT_DRIVE_PREFETCH_BLOCKS=4',
        '-I'+str(host/'crypto_mock'), '-Wno-deprecated-declarations', '-DVAULT_MOUNT_POINT="'+str(nopsram_root)+'"', str(host/'test_drive.c'),
        str(host/'support.c'), str(main/'vault_storage.c'), str(main/'vault_recovery.c'), str(main/'vault_config.c'),
        str(main/'vault_runtime.c'), str(main/'vault_msc.c'),
        '-lcrypto', '-o', str(nopsram_target)], check=True)
    subprocess.run([str(nopsram_target)], check=True)
    # Previous release's drive code vs current code on one card directory.
    compat_root = Path(temp)/'compat'
    compat_root.mkdir()
    old_src = host/'legacy'/'vault_drive_v1_1_0.c'
    binaries = {}
    for name, src, cache in (('old', old_src, 8), ('new', main/'vault_drive.c', 8),
                             ('small', main/'vault_drive.c', 4)):
        binaries[name] = Path(temp)/f'compat-{name}'
        subprocess.run(['gcc', '-std=gnu11', '-g', '-fsanitize=address,undefined',
            '-Werror=implicit-function-declaration', '-I'+str(host/'include'), '-I'+str(main),
            '-DVAULT_DRIVE_MAX_SECTORS=262144', '-DVAULT_DRIVE_TEST', f'-DVAULT_DRIVE_CACHE_BLOCKS={cache}',
            '-DDRIVE_SRC="'+str(src)+'"', '-DVAULT_MOUNT_POINT="'+str(compat_root)+'"',
            str(host/'test_drive_compat.c'), str(host/'support.c'), str(main/'vault_config.c'),
            '-lcrypto', '-o', str(binaries[name])], check=True)
    for name, step in (('old', 'old-write'), ('new', 'new-verify'), ('new', 'new-write'), ('old', 'old-verify'),
                       ('new', 'big-pending'), ('small', 'small-refuse'), ('new', 'big-replay')):
        subprocess.run([str(binaries[name]), step], check=True)
    print('Encrypted SD drive format compatible with the previous release in both directions', flush=True)
    print('A journal too big for a 4-block cache is kept for the board that wrote it', flush=True)
    if shutil.which('fsck.fat'):
        subprocess.run(['fsck.fat', '-n', str(disk_root/'host-volume.img')], check=True)
    else:
        print('fsck.fat unavailable: independent FAT32 check skipped.')
print('All host checks passed.')
