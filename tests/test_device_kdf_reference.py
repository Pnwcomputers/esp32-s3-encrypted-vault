"""Public test fixtures for the proposed device-bound KEK, not a vault reader.

Uses the Python standard library and independently checks the same fixture
with libgcrypt via its C API. Never supply actual device keys or credentials.
"""
import ctypes as C
import ctypes.util
import hashlib
import hmac
import struct

DEVICE = bytes(range(32))
VAULT = bytes(range(16, 32))
SALT = bytes(range(32, 48))
PIN = b"123456"
ROUNDS = 10000  # fixture only; no production cost policy
EXPECTED = tuple(bytes.fromhex(s) for s in (
    "f82c9b078b4c0e9f05f1aa6c289107f0b3d76b6b1d9896e22dcd35c62fb0868b",
    "a0c1053d5e0d04c18c61e9c346e0702fa9fa349234c57cc300ce4ab34ea95024",
    "094ab535ac1219e24f74ac9569f6d0b9fe5af4233a4441bf500787cc0f1d0428",
    "8834e2d240c821ae93c240ef23dc6f00fbe188c51148c53b14023a9204ca99db",
))


def context(vault, salt, rounds):
    if len(vault) != 16 or len(salt) != 16 or not 1 <= rounds <= 1000000:
        raise ValueError("invalid fixture parameters")
    return b"PNWC-Vault/wrap/v2\0" + vault + salt + struct.pack(">I", rounds)


def reference(device=DEVICE, vault=VAULT, salt=SALT, pin=PIN, rounds=ROUNDS):
    # Software-only fixture oracle. Firmware will not have device key bytes.
    if len(device) != 32 or not 6 <= len(pin) <= 63 or b"\0" in pin:
        raise ValueError("invalid fixture key or credential")
    pin.decode("utf-8", errors="strict")
    ctx = context(vault, salt, rounds)
    p = hashlib.pbkdf2_hmac("sha256", pin, salt, rounds, 32)
    d = hmac.digest(device, ctx + p, "sha256")
    prk = hmac.digest(salt, d, "sha256")
    kek = hmac.digest(prk, b"PNWC-Vault/KEK/v2\0" + vault + b"\x01", "sha256")
    return p, d, prk, kek


def test_known_answer():
    assert reference() == EXPECTED


def test_context_separation():
    for changed in (
        dict(device=b"\xff" * 32), dict(vault=b"\xff" * 16),
        dict(salt=b"\xff" * 16), dict(pin=b"123457"), dict(rounds=10001),
    ):
        assert reference(**changed)[-1] != EXPECTED[-1]


def test_parameter_bounds():
    for changed in (
        dict(device=b""), dict(vault=b""), dict(salt=b""), dict(rounds=0),
        dict(rounds=1000001), dict(pin=b"short"), dict(pin=b"abc\0def"),
        dict(pin=b"12345\xff"),
    ):
        try:
            reference(**changed)
        except ValueError:
            continue
        raise AssertionError(f"accepted invalid public fixture: {changed}")


def independent_gcrypt():
    """Use a separate crypto implementation, not a second OpenSSL API."""
    name = ctypes.util.find_library("gcrypt")
    if not name:
        raise RuntimeError("libgcrypt runtime is required for independent fixture checks")
    lib = C.CDLL(name)
    lib.gcry_check_version.argtypes = [C.c_char_p]
    lib.gcry_check_version.restype = C.c_char_p
    version = lib.gcry_check_version(None)
    assert version
    lib.gcry_kdf_derive.argtypes = [C.c_void_p, C.c_size_t, C.c_int, C.c_int,
                                  C.c_void_p, C.c_size_t, C.c_ulong,
                                  C.c_size_t, C.c_void_p]
    lib.gcry_kdf_derive.restype = C.c_uint
    lib.gcry_md_open.argtypes = [C.POINTER(C.c_void_p), C.c_int, C.c_uint]
    lib.gcry_md_open.restype = C.c_uint
    lib.gcry_md_setkey.argtypes = [C.c_void_p, C.c_void_p, C.c_size_t]
    lib.gcry_md_setkey.restype = C.c_uint
    lib.gcry_md_write.argtypes = [C.c_void_p, C.c_void_p, C.c_size_t]
    lib.gcry_md_write.restype = None
    lib.gcry_md_read.argtypes = [C.c_void_p, C.c_int]
    lib.gcry_md_read.restype = C.POINTER(C.c_ubyte)
    lib.gcry_md_close.argtypes = [C.c_void_p]
    lib.gcry_md_close.restype = None
    # Constants from libgcrypt's public gcrypt.h: PBKDF2=34, SHA256=8,
    # GCRY_MD_FLAG_HMAC=2.
    pb = C.create_string_buffer(32)
    assert lib.gcry_kdf_derive(PIN, len(PIN), 34, 8, SALT, len(SALT),
                               ROUNDS, 32, pb) == 0

    def mac(key, msg):
        handle = C.c_void_p()
        assert lib.gcry_md_open(C.byref(handle), 8, 2) == 0
        try:
            assert lib.gcry_md_setkey(handle, key, len(key)) == 0
            lib.gcry_md_write(handle, msg, len(msg))
            ptr = lib.gcry_md_read(handle, 8)
            assert ptr
            return C.string_at(ptr, 32)
        finally:
            lib.gcry_md_close(handle)

    d = mac(DEVICE, context(VAULT, SALT, ROUNDS) + pb.raw)
    prk = mac(SALT, d)
    kek = mac(prk, b"PNWC-Vault/KEK/v2\0" + VAULT + b"\x01")
    assert (pb.raw, d, prk, kek) == EXPECTED
    print("Independent libgcrypt " + version.decode() + " fixture passed", flush=True)


if __name__ == "__main__":
    test_known_answer()
    test_context_separation()
    test_parameter_bounds()
    independent_gcrypt()
    print("Candidate device KDF reference checks passed (public fixtures only)")
