# mlkem_native component

ML-KEM-768 (NIST FIPS 203) for the post-quantum Bluetooth unlock
([docs/POST_QUANTUM.md](../../../docs/POST_QUANTUM.md)).

| | |
|---|---|
| Upstream | [pq-code-package/mlkem-native](https://github.com/pq-code-package/mlkem-native) (Linux Foundation PQ Code Package) |
| Release | `v2.1.0`, commit `4d69d6b0358e678e3a694ea1bb8404a41770f68e` |
| License | Apache-2.0 OR ISC OR MIT ([LICENSE](LICENSE)) |
| Vendored | `mlkem/mlkem_native.c`, `mlkem/mlkem_native.h`, `mlkem/src/` without `src/native/` and `src/fips202/native/` (there is no Xtensa backend) |

The vendored files are unmodified. Local files:

- `vault_mlkem_config.h`: ML-KEM-768 only, static internal and public API,
  hardware RNG (`esp_fill_random`), keygen pairwise consistency test, large
  temporaries on the heap (internal RAM preferred).
- `vault_mlkem.c`: the single compilation unit and the `vault_mlkem768_*` wrappers.
- `include/vault_mlkem.h`: the API the firmware uses.

To update, replace the vendored files from a new tagged release, keep the
same exclusions, update the table above, and run `python tests/run_checks.py`
with `tests/requirements.txt` installed: it compares key generation,
encapsulation and decapsulation byte-for-byte against OpenSSL's ML-KEM.
