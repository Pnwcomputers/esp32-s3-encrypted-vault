"""Independent reference for the VPQ1 post-quantum unlock request.

Built only on pyca/cryptography (OpenSSL's ML-KEM-768, HKDF and AES-GCM), so
it shares no code with the firmware's mlkem-native/mbedTLS path. See
docs/POST_QUANTUM.md for the format; tests/run_checks.py cross-checks both
directions against tests/host/test_pq.c.
"""
import hashlib

from cryptography.hazmat.primitives import hashes
from cryptography.hazmat.primitives.asymmetric import mlkem
from cryptography.hazmat.primitives.ciphers.aead import AESGCM
from cryptography.hazmat.primitives.kdf.hkdf import HKDF

MAGIC = b"VPQ1"
INFO = b"esp32-vault ble-pq-unlock v1"
EK_SIZE, CT_SIZE, PIN_MAX, PIN_FIELD = 1184, 1088, 63, 64
PLAIN_SIZE = 2 + PIN_FIELD
REQUEST_SIZE = CT_SIZE + PLAIN_SIZE + 16


def _keys(ek: bytes, shared: bytes):
    ek_hash = hashlib.sha256(ek).digest()
    okm = HKDF(algorithm=hashes.SHA256(), length=44, salt=ek_hash, info=INFO).derive(shared)
    return okm[:32], okm[32:], MAGIC + ek_hash[:8]


def key_id(ek: bytes) -> bytes:
    return hashlib.sha256(ek).digest()[:8]


def plaintext(read_only: bool, pin: str) -> bytes:
    raw = pin.encode("utf-8")
    if not 1 <= len(raw) <= PIN_MAX or b"\0" in raw:
        raise ValueError("PIN must be 1-63 UTF-8 bytes without NUL")
    return bytes([1 if read_only else 0, len(raw)]) + raw + bytes(PIN_FIELD - len(raw))


def seal(ek: bytes, read_only: bool, pin: str) -> bytes:
    """The phone's side: encapsulate to the vault's key and seal mode + PIN."""
    if len(ek) != EK_SIZE:
        raise ValueError("ML-KEM-768 encapsulation key must be 1184 bytes")
    shared, ct = mlkem.MLKEM768PublicKey.from_public_bytes(ek).encapsulate()
    key, nonce, aad = _keys(ek, shared)
    return ct + AESGCM(key).encrypt(nonce, plaintext(read_only, pin), aad)


def open_request(seed: bytes, request: bytes):
    """The vault's side, for a key pair given by its 64-byte FIPS 203 seed."""
    if len(request) != REQUEST_SIZE:
        raise ValueError("wrong request size")
    dk = mlkem.MLKEM768PrivateKey.from_seed_bytes(seed)
    ek = dk.public_key().public_bytes_raw()
    key, nonce, aad = _keys(ek, dk.decapsulate(request[:CT_SIZE]))
    plain = AESGCM(key).decrypt(nonce, request[CT_SIZE:], aad)
    mode, length = plain[0], plain[1]
    if mode > 1 or not 1 <= length <= PIN_MAX or any(plain[2 + length:]) or 0 in plain[2:2 + length]:
        raise ValueError("malformed plaintext")
    return mode == 1, plain[2:2 + length].decode("utf-8")


def public_key(seed: bytes) -> bytes:
    return mlkem.MLKEM768PrivateKey.from_seed_bytes(seed).public_key().public_bytes_raw()
