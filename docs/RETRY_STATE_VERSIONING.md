# Retry record versioning and enrollment boundary

This change is a reversible hardening step for the existing development
firmware. It does not implement device enrollment, bind a vault identity
to the chip, or establish tamper-proof persistence.

## Source-backed state handling

The pinned [ESP-IDF v5.5.5 NVS API](https://github.com/espressif/esp-idf/blob/v5.5.5/components/nvs_flash/include/nvs.h)
distinguishes missing namespace/key from type mismatch and other storage
errors. The [NVS implementation](https://github.com/espressif/esp-idf/blob/v5.5.5/components/nvs_flash/src/nvs_handle_simple.cpp)
writes during set; the current commit API checks handle validity.
Both calls must succeed before using an initialized record.

The existing namespace is `vault_rt`; the existing unsigned 16-bit
`auth_fail` count is unchanged. New unsigned 16-bit `auth_schema` is
set to 1. This is an application schema version, not an eFuse security
version or an immutable lifecycle marker.

| Marker | Counter | Startup result |
| --- | --- | --- |
| Missing | Missing | Development initialization: write zero count then marker |
| Missing | Present | Legacy migration: keep the existing count, write marker |
| Version 1 | Present | Load count, restart its delay |
| Version 1 | Missing | Stop; do not regenerate count |
| Unknown version | Any | Stop; do not overwrite either record |
| Read/open error other than missing | Any | Stop |

The counter is written before the marker on initialization. Interruption
between those operations leaves a legacy-compatible count; a subsequent
boot can finish migration without resetting the count. This is an intended
property of the write ordering, exercised in the host adapter. It is not
a measured result for real flash power interruptions.

The current runtime still reserves attempts before evaluation and only
clears them after accepted authentication. The marker cannot distinguish
a fully erased namespace from a fresh or legacy device. A marker deleted
alone is migrated if the count survives. A copied or replayed complete
record is not rejected; a known credential on an unrelated card can still
clear the shared count. Do not rely on this scheme for physical security
or enrolled production devices. A fault during authentication blocks
new credential checks for the current boot; a later boot re-reads NVS.

## Evidence

The native host regression tests exercise missing count with marker,
unknown version, retained nonzero legacy count, schema write failure,
interrupted initial setup, and ordinary retry behavior. Inspect the
latest CI execution before claiming the tests passed. There is no physical
enrollment or power-loss result in this change.

## Next enrollment dependencies

An enrolled unit needs an independently anchored lifecycle state, a stable
vault identity authenticated by the future wrapper/DEK, and an authorized
enrollment and replacement procedure. Current legacy metadata includes
a PIN wrapping salt that may change on credential change; do not use that
salt as a stable identity. Review the exact future wrapper format before
binding an identity. Store the allowed vault ID/key generation and retry
policy together, refuse a mismatched card before any credential-derived
session, and clear the budget only after a valid authentication for the
enrolled identity. The marker here is not a substitute for those controls.

No eFuses, keys, card formats, user settings, or release provisioning
are changed. See [production security](PRODUCTION_SECURITY.md) and
[device key migration](DEVICE_KEY_MIGRATION.md).
