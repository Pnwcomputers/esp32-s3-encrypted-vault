"""tools/extract_vault_files.py against cards written by the real vault_storage.c.

The test_ functions run everywhere. round_trip() needs the native test program
and is called by run_checks.py.
"""
from contextlib import redirect_stderr, redirect_stdout
import hashlib
import io
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory
from unittest.mock import patch

import recovery_reference
from tools import extract_vault_files as tool

ROOT = Path(__file__).resolve().parents[1]
PIN, NEW_PIN = 'pin-42', 'pässwörd ✓'


def run(*argv, secret=None):
    """Run the tool; return its exit code and everything it printed."""
    out = io.StringIO()

    def ask(_prompt):
        assert secret is not None, 'the tool asked for a secret too early'
        return secret

    with redirect_stdout(out), redirect_stderr(out):
        code = tool.main([str(arg) for arg in argv], ask=ask)
    assert not secret or secret not in out.getvalue()
    return code, out.getvalue()


def test_recovery_codes_match_the_reference():
    for secret in (bytes(16), bytes([255]) * 16, bytes(range(16)), os.urandom(16)):
        code = recovery_reference.encode(secret)
        assert tool.decode_recovery_code(code) == secret
        assert tool.decode_recovery_code(code.lower().replace('-', ' ').replace('0', 'o').replace('1', 'l')) == secret
        for bad, message in ((('1' if code[0] == '0' else '0') + code[1:], 'typo'), (code[:-1], '29'), (code[:-1] + '!', 'only')):
            try:
                tool.decode_recovery_code(bad)
            except tool.VaultError as error:
                assert message in str(error)
            else:
                raise AssertionError(f'accepted {bad}')


def test_secrets_are_never_taken_from_the_command_line():
    for option in (['--pin', PIN], [f'--pin={PIN}'], ['--passphrase', PIN], ['--recovery-key=ABC'], [PIN]):
        with redirect_stderr(io.StringIO()):
            try:
                tool.main(['list', 'card', *option])
            except SystemExit as stop:
                assert stop.code == 2
            else:
                raise AssertionError(option)


def test_names_are_made_safe_for_the_computer():
    for name, wanted in (('a.txt', 'a.txt'), ('Fotos ✓.jpg', 'Fotos ✓.jpg'), ('a:b"<c>.txt', 'a_b__c_.txt'),
                         ('../../x', '.._.._x'), ('..', '_'), ('nul.txt', '_nul.txt'), ('end. ', 'end'),
                         ('\x1b[2J', '_[2J'), ('C:\\x', 'C__x')):
        assert tool.safe_name(name) == wanted, name
    assert tool.shown('a\x1b[2J\x9b') == 'a?[2J?'


def test_output_folder_is_empty_and_off_the_card():
    with TemporaryDirectory() as temp:
        card = Path(temp) / 'card'
        (card / 'vault').mkdir(parents=True)
        (card / 'vault' / 'index.enc').write_bytes(b'')
        used = Path(temp) / 'used'
        used.mkdir()
        (used / 'file').touch()
        with patch('os.path.ismount', lambda path: Path(path) == card.resolve()):
            for output, message in ((card / 'out', 'never writes'), (card, 'never writes'),
                                    (card / 'vault' / 'files' / 'out', 'never writes'),
                                    (Path(temp) / 'used' / '..' / 'card' / 'out', 'never writes'), (used, 'not empty')):
                code, text = run('extract', card, '--output', output)
                assert code == 1 and message in text, text
        assert [p.name for p in card.rglob('*')] == ['vault', 'index.enc']
        assert run('list', Path(temp) / 'used')[0] == 1


def tree(folder):
    """Everything about a folder that a write would change."""
    return {str(path.relative_to(folder)): (path.stat().st_mtime_ns, path.is_file() and path.read_bytes())
            for path in (folder, *folder.rglob('*'))}


def hashes(folder):
    return {path.name: hashlib.sha256(path.read_bytes()).hexdigest() for path in folder.iterdir()}


def prompt_on_a_terminal(card):
    """The real prompt: typed on a terminal, not echoed, refused without one."""
    import pty
    command = [sys.executable, str(ROOT / 'tools' / 'extract_vault_files.py'), 'list', str(card)]
    piped = subprocess.run(command, input=f'{PIN}\n', capture_output=True, text=True, start_new_session=True)
    assert piped.returncode == 1 and 'Run this in a terminal' in piped.stderr, piped.stderr
    child, terminal = pty.fork()
    if not child:
        os.execv(command[0], command)
    seen = b''
    while b'not shown' not in seen:
        seen += os.read(terminal, 1024)
    os.write(terminal, f'{PIN}\n'.encode())
    try:
        while part := os.read(terminal, 1024):
            seen += part
    except OSError:  # Linux reports a closed terminal this way
        pass
    os.close(terminal)
    assert os.waitpid(child, 0)[1] == 0 and b'4097.bin' in seen and PIN.encode() not in seen, seen


def round_trip(program, card, temp):
    """Write a card with the firmware's code, then read it with the tool."""
    def firmware(*argv):
        return subprocess.run([str(program), *map(str, argv)], check=True, capture_output=True, text=True).stdout.strip()

    code = firmware('create', PIN)
    assert run('list', card, secret=PIN) == (0, '0 file(s) in the phone and desktop file area\n')
    source = temp / 'source'
    source.mkdir()
    for size in (0, 1, 4095, 4096, 4097, 65536, 3000000):
        (source / f'{size}.bin').write_bytes(os.urandom(size))
    (source / 'Fotos ✓ é.jpg').write_bytes(os.urandom(5000))
    (source / 'CON "x".txt').write_bytes(b'a name that Windows refuses')
    (source / 'gone.txt').write_bytes(b'deleted again')
    firmware('upload', PIN, *source.iterdir())
    (source / '4095.bin').write_bytes(os.urandom(9000))
    firmware('upload', PIN, source / '4095.bin')  # replaces the first one
    firmware('delete', PIN, 'gone.txt')
    (source / 'gone.txt').unlink()
    originals = hashes(source)
    prompt_on_a_terminal(card)

    # Neither key changes a byte or a timestamp on the card.
    before = tree(card)
    outputs = iter(temp / f'out{n}' for n in range(1000))
    wanted = {tool.safe_name(name): digest for name, digest in originals.items()}
    for option, secret in (([], PIN), (['--recovery-key'], code), (['--recovery-key'], code.lower().replace('-', ' '))):
        exit_code, text = run('list', card, *option, secret=secret)
        assert exit_code == 0 and all(name in text for name in originals) and 'gone.txt' not in text, text
        out = next(outputs)
        exit_code, text = run('extract', card / 'vault', '--output', out, *option, secret=secret)
        assert exit_code == 0 and hashes(out) == wanted, text
        assert all(f'{digest}  {name}' in text for name, digest in wanted.items())
    out = next(outputs)
    assert run('extract', card, '--output', out, '--name', '4097.bin', secret=PIN)[0] == 0
    assert hashes(out) == {'4097.bin': originals['4097.bin']}
    assert run('extract', card, '--output', next(outputs), '--name', 'gone.txt', secret=PIN)[0] == 1

    # Wrong secrets give nothing.
    other = recovery_reference.encode(os.urandom(16))
    for option, secret, message in (([], 'pin-43', 'Wrong PIN'), ([], '', '1 to 63'), ([], code, 'Wrong PIN'),
                                    (['--recovery-key'], other, 'does not match'),
                                    (['--recovery-key'], PIN, '30 letters')):
        out = next(outputs)
        exit_code, text = run('extract', card, '--output', out, *option, secret=secret)
        assert exit_code == 1 and message in text and not any(out.iterdir()), text
    assert tree(card) == before

    def refuses(change, *names, message, secret=PIN, option=()):
        """Apply a change to a copy of the card: these files are refused, all others are intact."""
        copy, out = temp / 'copy', next(outputs)
        shutil.copytree(card, copy)
        change(copy / 'vault')
        exit_code, text = run('extract', copy, '--output', out, *option, secret=secret)
        shutil.rmtree(copy)
        assert exit_code == 1 and message in text, (names, text)
        expected = {tool.safe_name(name): digest for name, digest in originals.items() if name not in names}
        assert hashes(out) == (expected if names else {}), names
        assert text.count('REFUSED') == len(names), text

    records = {name: file_id for file_id, name, _ in
               tool.load_index(card / 'vault', tool.aes_gcm(tool.key_from_pin(card / 'vault', PIN)))}

    def edit(path, position, truncate=None, append=b''):
        def change(vault):
            data = bytearray((vault / path).read_bytes())
            if truncate is not None:
                del data[truncate:]
            elif not append:
                data[position] ^= 1
            (vault / path).write_bytes(data + append)
        return change

    # One changed bit anywhere: container header, chunk header, nonce, tag, data.
    path = f'files/{records["4097.bin"].hex()}.bin'
    length = (card / 'vault' / path).stat().st_size
    assert length == 40 + 36 + 4096 + 36 + 1
    second = 40 + 36 + 4096
    for position in (0, 4, 8, 24, 32, 36, 40, 44, 48, 60, 76, 2000, second - 1, second, second + 8, second + 20, length - 1):
        refuses(edit(path, position), '4097.bin', message='REFUSED  4097.bin')
    # Cut off at any place, or longer than it should be.
    for kept in (0, 39, 40, 75, 76, 1000, second, second + 36, length - 1):
        refuses(edit(path, None, truncate=kept), '4097.bin', message='it is cut off')
    refuses(edit(path, None, append=b'\0'), '4097.bin', message='extra data')
    empty = f'files/{records["0.bin"].hex()}.bin'
    refuses(edit(empty, 60), '0.bin', message='REFUSED  0.bin')
    refuses(lambda vault: (vault / path).unlink(), '4097.bin', message='missing on the card')

    def swap(vault):  # another file's valid data under this file's name
        (vault / path).write_bytes((vault / f'files/{records["4096.bin"].hex()}.bin').read_bytes())
    refuses(swap, '4097.bin', message='does not match the file list')

    def swap_chunks(vault):
        name = vault / f'files/{records["65536.bin"].hex()}.bin'
        data, step = bytearray(name.read_bytes()), 36 + 4096
        first, other = data[40:40 + step], data[40 + step:40 + 2 * step]
        first[:4], other[:4] = struct.pack('<I', 1), struct.pack('<I', 0)
        data[40:40 + 2 * step] = other + first
        name.write_bytes(data)
    refuses(swap_chunks, '65536.bin', message='REFUSED  65536.bin')

    # The file list and both key records.
    for position in (0, 4, 5, 17, 21, 37, 200):
        refuses(edit('index.enc', position), message='index.enc')
    refuses(edit('index.enc', None, truncate=-1), message='cut off')
    refuses(edit('index.enc', None, append=b'\0'), message='wrong length')
    for name, option, secret in (('vault.meta', (), PIN), ('recovery.key', ('--recovery-key',), code)):
        for position in (0, 4, 8, 20, 50, 70, 100):
            refuses(edit(name, position), message=name, secret=secret, option=option)
        refuses(edit(name, None, truncate=-1), message='cut off', secret=secret, option=option)
        refuses(lambda vault: (vault / name).unlink(), message='missing', secret=secret, option=option)

    # The recovery key doesn't need vault.meta.
    copy, out = temp / 'no-meta', next(outputs)
    shutil.copytree(card, copy)
    (copy / 'vault' / 'vault.meta').unlink()
    assert run('extract', copy, '--output', out, '--recovery-key', secret=code)[0] == 0 and hashes(out) == wanted

    # An interrupted save leaves only the .bak copy. It is read, not renamed.
    copy = temp / 'interrupted'
    shutil.copytree(card, copy)
    for name in ('vault.meta', 'index.enc', 'recovery.key'):
        (copy / 'vault' / name).rename(copy / 'vault' / f'{name}.bak')
    (copy / 'vault' / 'usb-drive.hdr').touch()
    state = tree(copy)
    for option, secret in (([], PIN), (['--recovery-key'], code)):
        out = next(outputs)
        exit_code, text = run('extract', copy, '--output', out, *option, secret=secret)
        assert exit_code == 0 and hashes(out) == wanted and 'encrypted USB drive' in text, text
    assert tree(copy) == state

    # A changed PIN: the old one stops working here too, the recovery key goes on.
    firmware('change', PIN, NEW_PIN)
    assert run('list', card, secret=PIN)[0] == 1
    for option, secret in (([], NEW_PIN), (['--recovery-key'], code)):
        out = next(outputs)
        assert run('extract', card, '--output', out, *option, secret=secret)[0] == 0 and hashes(out) == wanted
