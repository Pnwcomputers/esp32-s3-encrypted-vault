"""Independent reference for the recovery-key format (docs/RECOVERY_KEY.md).

Used by run_checks.py to cross-check the firmware's C implementation, and
usable on its own by an offline recovery tool:

    python3 tests/recovery_reference.py unwrap <recovery.key> <CODE>

Code encoding needs only the standard library. Unwrapping/wrapping the data
key needs the `cryptography` package for AES-GCM.
"""
import hashlib
import os
import struct
import sys

ALPHABET = '0123456789ABCDEFGHJKMNPQRSTVWXYZ'  # Crockford base32
CHECK_LABEL = b'PNWC-VAULT-RECOVERY-v1'
MAGIC = 0x564C5452  # "VLTR"
VERSION = 1
SECRET_SIZE = 16
HEADER = struct.Struct('<IB3sI4s32s')  # magic, version, reserved, iterations, key_id, salt (= GCM AAD)
RECORD_SIZE = HEADER.size + 12 + 32 + 16


def check_bits(secret: bytes) -> int:
    d = hashlib.sha256(CHECK_LABEL + secret).digest()
    return int.from_bytes(d[:3], 'big') >> 2  # first 22 bits


def encode(secret: bytes) -> str:
    assert len(secret) == SECRET_SIZE
    value = (int.from_bytes(secret, 'big') << 22) | check_bits(secret)
    symbols = [ALPHABET[(value >> (5 * (29 - i))) & 31] for i in range(30)]
    return '-'.join(''.join(symbols[i:i + 5]) for i in range(0, 30, 5))


class CodeError(ValueError):
    pass


class TypoError(ValueError):
    pass


def decode(text: str) -> bytes:
    table = {c: i for i, c in enumerate(ALPHABET)}
    table.update({'O': 0, 'I': 1, 'L': 1})
    values = []
    for ch in text.upper():
        if ch in '- ':
            continue
        if ch not in table:
            raise CodeError(f'invalid character {ch!r}')
        values.append(table[ch])
    if len(values) != 30:
        raise CodeError('a recovery key has 30 characters')
    value = 0
    for v in values:
        value = (value << 5) | v
    secret = (value >> 22).to_bytes(SECRET_SIZE, 'big')
    if value & ((1 << 22) - 1) != check_bits(secret):
        raise TypoError('typo check failed')
    return secret


def kek(secret: bytes, salt: bytes, iterations: int) -> bytes:
    return hashlib.pbkdf2_hmac('sha256', secret, salt, iterations, 32)


def unwrap(record: bytes, code: str) -> bytes:
    from cryptography.hazmat.primitives.ciphers.aead import AESGCM
    if len(record) != RECORD_SIZE:
        raise ValueError('recovery.key has the wrong size')
    magic, version, _reserved, iterations, _key_id, salt = HEADER.unpack_from(record)
    if magic != MAGIC or version != VERSION:
        raise ValueError('not a version 1 recovery.key')
    iv = record[HEADER.size:HEADER.size + 12]
    body = record[HEADER.size + 12:]  # wrapped key || tag, as AESGCM expects
    return AESGCM(kek(decode(code), salt, iterations)).decrypt(iv, body, record[:HEADER.size])


def wrap(dek: bytes, secret: bytes, iterations: int = 10000) -> bytes:
    from cryptography.hazmat.primitives.ciphers.aead import AESGCM
    header = HEADER.pack(MAGIC, VERSION, b'\0\0\0', iterations, os.urandom(4), os.urandom(32))
    iv = os.urandom(12)
    salt = header[-32:]
    return header + iv + AESGCM(kek(secret, salt, iterations)).encrypt(iv, dek, header)


if __name__ == '__main__':
    if len(sys.argv) == 3 and sys.argv[1] == 'encode':
        print(encode(bytes.fromhex(sys.argv[2])))
    elif len(sys.argv) == 4 and sys.argv[1] == 'unwrap':
        with open(sys.argv[2], 'rb') as f:
            print(unwrap(f.read(), sys.argv[3]).hex())
    else:
        sys.exit(__doc__)
