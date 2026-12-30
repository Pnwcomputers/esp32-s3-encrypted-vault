#!/usr/bin/env python3
"""List and extract phone and desktop files from a vault card, without the board.

    python tools/extract_vault_files.py list /path/to/card
    python tools/extract_vault_files.py extract /path/to/card --output recovered

It asks for the PIN or passphrase; add --recovery-key to use the recovery key.
Neither can be given on the command line. The card is only read. Every file is
checked before it is kept: a changed or cut-off file is refused.

It covers the file area that the web page and the desktop client use. It does
NOT read the encrypted USB drive (usb-*.enc). Needs `pip install cryptography`.
Formats: firmware/main/vault_storage.h and docs/RECOVERY_KEY.md.
"""
import argparse
import getpass
import hashlib
import os
from pathlib import Path
import struct
import sys
import warnings

META = struct.Struct('<IB3sI32s12s48s')      # vault_meta_header_t; wrapped key and tag as one field
RECOVERY = struct.Struct('<IB3sI4s32s12s48s')  # vault_recovery_record_t, likewise
RECOVERY_AAD = 48                            # everything before the nonce
INDEX = struct.Struct('<IB12sI16s')          # written field by field in save_index()
RECORD = struct.Struct('<16s128sQQ')         # vault_file_record_t
CONTAINER = struct.Struct('<IB3s16sQII')     # vault_container_header_t
CHUNK = struct.Struct('<II12s16s')           # vault_chunk_header_t
CHUNK_AAD = struct.Struct('<I16sII')         # magic, file ID, chunk index, length
META_MAGIC, FILE_MAGIC, INDEX_MAGIC, RECOVERY_MAGIC = 0x564C544B, 0x564C5446, 0x564C5449, 0x564C5452
CHUNK_SIZE, MAX_FILES = 4096, 256
CODE_ALPHABET = '0123456789ABCDEFGHJKMNPQRSTVWXYZ'
CODE_LABEL = b'PNWC-VAULT-RECOVERY-v1'
RESERVED_NAMES = {'CON', 'PRN', 'AUX', 'NUL', *(f'{kind}{n}' for kind in ('COM', 'LPT') for n in range(1, 10))}


class VaultError(Exception):
    """A message for the person running the tool."""


def aes_gcm(key):
    try:
        from cryptography.hazmat.primitives.ciphers.aead import AESGCM
    except ImportError:
        raise VaultError('This tool needs the cryptography package: python -m pip install cryptography') from None
    return AESGCM(key)


def decrypt(cipher, nonce, data, aad):
    """The plaintext, or None when the data doesn't match its tag."""
    from cryptography.exceptions import InvalidTag
    try:
        return cipher.decrypt(nonce, data, aad)
    except InvalidTag:
        return None


def find_vault(card):
    """Accept the card itself or its vault folder; return the vault folder."""
    card = Path(card)
    for folder in (card / 'vault', card):
        if any((folder / name).is_file() for name in ('index.enc', 'index.enc.bak')):
            return folder
    raise VaultError(f'No vault found in {card}: vault/index.enc is missing')


def read_record(vault, name):
    """Read a small file. After an interrupted save only the .bak copy is left;
    the firmware renames it back, this tool just reads it."""
    for path in (vault / name, vault / f'{name}.bak'):
        try:
            with open(path, 'rb') as stream:
                return stream.read(INDEX.size + MAX_FILES * RECORD.size + 1)
        except FileNotFoundError:
            continue
    raise VaultError(f'{name} is missing on this card')


def derive(password, salt, iterations, name):
    if not 1000 <= iterations <= 1000000:
        raise VaultError(f'{name} is damaged or has an unsupported format')
    return hashlib.pbkdf2_hmac('sha256', password, salt, iterations, 32)


def key_from_pin(vault, pin):
    password = pin.encode('utf-8')
    if not 1 <= len(password) <= 63:
        raise VaultError('A PIN or passphrase has 1 to 63 bytes')
    data = read_record(vault, 'vault.meta')
    if len(data) < META.size:
        raise VaultError('vault.meta is cut off')
    magic, version, _, iterations, salt, nonce, wrapped = META.unpack_from(data)
    if magic != META_MAGIC or version != 1:
        raise VaultError('vault.meta is damaged or has an unsupported format')
    key = decrypt(aes_gcm(derive(password, salt, iterations, 'vault.meta')), nonce, wrapped, data[:4])
    if key is None:
        raise VaultError('Wrong PIN or passphrase, or vault.meta is damaged')
    return key


def decode_recovery_code(text):
    """The 16 secret bytes of a typed recovery key (docs/RECOVERY_KEY.md)."""
    values = []
    for char in text.upper():
        if char in '- ':
            continue
        value = CODE_ALPHABET.find({'O': '0', 'I': '1', 'L': '1'}.get(char, char))
        if value < 0:
            raise VaultError('A recovery key has only letters and digits; check it and try again')
        values.append(value)
    if len(values) != 30:
        raise VaultError(f'A recovery key has 30 letters and digits; this one has {len(values)}')
    number = 0
    for value in values:
        number = number << 5 | value
    secret = (number >> 22).to_bytes(16, 'big')
    if number & (1 << 22) - 1 != int.from_bytes(hashlib.sha256(CODE_LABEL + secret).digest()[:3], 'big') >> 2:
        raise VaultError('That recovery key has a typo; check each character')
    return secret


def key_from_recovery(vault, code):
    secret = decode_recovery_code(code)
    data = read_record(vault, 'recovery.key')
    if len(data) < RECOVERY.size:
        raise VaultError('recovery.key is cut off')
    magic, version, _, iterations, _, salt, nonce, wrapped = RECOVERY.unpack_from(data)
    if magic != RECOVERY_MAGIC or version != 1:
        raise VaultError('recovery.key is damaged or has an unsupported format')
    key = decrypt(aes_gcm(derive(secret, salt, iterations, 'recovery.key')), nonce, wrapped, data[:RECOVERY_AAD])
    if key is None:
        raise VaultError('That recovery key does not match this card, or recovery.key is damaged')
    return key


def load_index(vault, cipher):
    """Return [(file ID, name, size)] from the authenticated file list."""
    data = read_record(vault, 'index.enc')
    if len(data) < INDEX.size:
        raise VaultError('The file list (index.enc) is cut off')
    magic, version, nonce, count, tag = INDEX.unpack_from(data)
    if magic != INDEX_MAGIC or version != 1 or count > MAX_FILES:
        raise VaultError('The file list (index.enc) is damaged or has an unsupported format')
    if len(data) != INDEX.size + count * RECORD.size:
        raise VaultError('The file list (index.enc) is cut off or has the wrong length')
    plain = decrypt(cipher, nonce, data[INDEX.size:] + tag, struct.pack('<I', count))
    if plain is None:
        raise VaultError('The file list (index.enc) was changed or is damaged')
    return [(file_id, name.split(b'\0', 1)[0].decode('utf-8', 'backslashreplace'), size)
            for file_id, name, size, _ in RECORD.iter_unpack(plain)]


def read_chunks(vault, cipher, file_id, size):
    """Yield the file's checked chunks, with the same checks as the firmware."""
    try:
        stream = open(vault / 'files' / f'{file_id.hex()}.bin', 'rb')
    except FileNotFoundError:
        raise VaultError('its data is missing on the card') from None
    with stream:
        def take(length):
            data = stream.read(length)
            if len(data) != length:
                raise VaultError('it is cut off')
            return data

        chunks = max(1, (size + CHUNK_SIZE - 1) // CHUNK_SIZE)
        magic, version, _, stored_id, stored_size, chunk_size, total = CONTAINER.unpack(take(CONTAINER.size))
        if (magic, version, stored_id, stored_size, chunk_size, total) != \
                (FILE_MAGIC, 1, file_id, size, CHUNK_SIZE, chunks):
            raise VaultError('its header does not match the file list')
        for number in range(chunks):
            index, length, nonce, tag = CHUNK.unpack(take(CHUNK.size))
            if index != number or length != min(CHUNK_SIZE, size - number * CHUNK_SIZE):
                raise VaultError('it was changed or is damaged')
            plain = decrypt(cipher, nonce, take(length) + tag, CHUNK_AAD.pack(FILE_MAGIC, file_id, number, length))
            if plain is None:
                raise VaultError('it was changed or is damaged')
            yield plain
        if stream.read(1):
            raise VaultError('it has extra data at the end')


def shown(name):
    """A stored name without characters that could control the terminal."""
    return ''.join(char if char.isprintable() else '?' for char in name)


def safe_name(name):
    """A stored name as one plain file name that Windows accepts too."""
    name = ''.join('_' if char in '<>:"/\\|?*' or not char.isprintable() else char for char in name).rstrip('. ')
    if name.split('.')[0].rstrip().upper() in RESERVED_NAMES:
        name = f'_{name}'
    return name or '_'


def output_folder(path, vault):
    """Create the output folder. It must be empty and off the card."""
    path = Path(path)
    card = vault.resolve()
    if os.path.ismount(card.parent):  # the card itself, not a copy of its vault folder
        card = card.parent
    if card in (path.resolve(), *path.resolve().parents):
        raise VaultError(f'The output folder must not be inside {card}, because this tool never writes to the card')
    path.mkdir(parents=True, exist_ok=True)
    if any(path.iterdir()):
        raise VaultError(f'The output folder {path} is not empty; choose a new one')
    return path


def extract_one(vault, cipher, record, folder):
    """Write one file. It gets its real name only after its last check passed."""
    file_id, name, size = record
    partial = folder / f'{file_id.hex()}.part'
    digest = hashlib.sha256()
    try:
        with open(partial, 'xb') as out:
            for plain in read_chunks(vault, cipher, file_id, size):
                out.write(plain)
                digest.update(plain)
        wanted = Path(safe_name(name))
        target, number = folder / wanted, 1
        while target.exists():  # for example two names that differ only in case
            number += 1
            target = folder / f'{wanted.stem} ({number}){wanted.suffix}'
        partial.rename(target)
    except BaseException:
        partial.unlink(missing_ok=True)
        raise
    return target, digest.hexdigest()


def run(args, ask):
    vault = find_vault(args.card)
    if args.command == 'extract':
        folder = output_folder(args.output, vault)
    if args.recovery_key:
        key = key_from_recovery(vault, ask('Recovery key (not shown): '))
    else:
        key = key_from_pin(vault, ask('PIN or passphrase (not shown): '))
    cipher = aes_gcm(key)
    records = load_index(vault, cipher)
    if any((vault / name).exists() for name in ('usb-drive.hdr', 'usb-drive.hdr.bak', 'usb-drive.txn')):
        print('Note: this card also holds an encrypted USB drive. This tool does not read it.')
    print(f'{len(records)} file(s) in the phone and desktop file area')
    if args.command == 'list':
        for _, name, size in records:
            print(f'{size:>12,}  {shown(name)}')
        return 0
    if args.name:
        unknown = set(args.name) - {name for _, name, _ in records}
        if unknown:
            raise VaultError(f'Not on this card: {", ".join(sorted(map(shown, unknown)))}')
        records = [record for record in records if record[1] in args.name]
    refused = 0
    for record in records:
        try:
            target, digest = extract_one(vault, cipher, record, folder)
        except VaultError as error:
            refused += 1
            print(f'REFUSED  {shown(record[1])}: {error}', file=sys.stderr)
        else:
            print(f'{digest}  {target.name}')
    print(f'{len(records) - refused} file(s) extracted to {folder}, {refused} refused')
    print('The extracted files are NOT encrypted.')
    return 1 if refused else 0


def ask_hidden(prompt):
    """Ask on the terminal without showing what is typed; never fall back to showing it."""
    with warnings.catch_warnings():
        warnings.simplefilter('error', getpass.GetPassWarning)
        try:
            return getpass.getpass(prompt)
        except (getpass.GetPassWarning, EOFError):
            raise VaultError('Run this in a terminal: the PIN or recovery key is typed in, not passed along') from None


def main(argv=None, ask=ask_hidden):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter,
                                     allow_abbrev=False)
    commands = parser.add_subparsers(dest='command', required=True)
    for name, text in (('list', 'show the names and sizes'), ('extract', 'decrypt the files into a new folder')):
        command = commands.add_parser(name, help=text, allow_abbrev=False)
        command.add_argument('card', help='the mounted card, or a copy of it')
        command.add_argument('--recovery-key', action='store_true', help='ask for the recovery key instead of the PIN')
        if name == 'extract':
            command.add_argument('--output', required=True, help='a new or empty folder that is not on the card')
            command.add_argument('--name', action='append', help='extract only this file; can be repeated')
    args = parser.parse_args(argv)
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, 'reconfigure'):
            stream.reconfigure(errors='replace')
    try:
        return run(args, ask)
    except VaultError as error:
        print(f'Error: {error}', file=sys.stderr)
    except OSError as error:
        print(f'Error: {error.strerror}: {error.filename}', file=sys.stderr)
    except KeyboardInterrupt:
        print('\nStopped.', file=sys.stderr)
    return 1


if __name__ == '__main__':
    sys.exit(main())
