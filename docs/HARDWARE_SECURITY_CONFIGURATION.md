# Separate hardware security configuration contract

**Inactive specification only.** This is not a build overlay, an executable
production profile or a command to provision a unit. First boot of firmware
with hardware Secure Boot or release flash encryption enabled can change
eFuses permanently. No flashable security-enabled image is built here.

The machine-readable [configuration contract](../firmware/security/production.contract.json)
records a candidate for ESP-IDF v5.5.5 / ESP32-S3. It is kept outside the
normal SDK defaults and is not consumed by the development release or OTA
lab build. The read-only checker tests a *resolved* configuration against it.

## Primary source mapping

| Required control | Exact tagged source |
| --- | --- |
| Secure Boot v2, RSA scheme, external signing, release flash encryption, JTAG and ROM download choices | [bootloader Kconfig v5.5.5](https://github.com/espressif/esp-idf/blob/v5.5.5/components/bootloader/Kconfig.projbuild) |
| NVS encryption | [NVS Kconfig v5.5.5](https://github.com/espressif/esp-idf/blob/v5.5.5/components/nvs_flash/Kconfig) |
| NVS key protection with flash encryption | [NVS security provider v5.5.5](https://github.com/espressif/esp-idf/blob/v5.5.5/components/nvs_sec_provider/Kconfig) |
| Application rollback and anti-rollback | [OTA reference v5.5.5](https://docs.espressif.com/projects/esp-idf/en/v5.5.5/esp32s3/api-reference/system/ota.html) |
| No core dumps | [core dump Kconfig v5.5.5](https://github.com/espressif/esp-idf/blob/v5.5.5/components/espcoredump/Kconfig) |
| Application and bootloader log levels | [log Kconfig v5.5.5](https://github.com/espressif/esp-idf/blob/v5.5.5/components/log/Kconfig.level), [bootloader log Kconfig v5.5.5](https://github.com/espressif/esp-idf/blob/v5.5.5/components/bootloader/Kconfig.log) |
| Primary/secondary console disabled | [system Kconfig v5.5.5](https://github.com/espressif/esp-idf/blob/v5.5.5/components/esp_system/Kconfig) |
| Virtual eFuse mode | [eFuse Kconfig v5.5.5](https://github.com/espressif/esp-idf/blob/v5.5.5/components/efuse/Kconfig) |

The contract deliberately does not enable anti-rollback for the first
candidate because acceptance may advance the irreversible security-version
floor. It requires the operator to explicitly compare either secure ROM
download or permanent ROM download disable; neither choice is approved
by passing the checker. It rejects insecure download mode and insecure
Secure Boot overrides. External signing is a policy choice; a signing
workflow, signing key custody, signed bootloader/application sizes and
generated flash arguments must still be verified. It selects the proposed
partition table, but does not validate binary layout or key allocation.

Application and bootloader logging and both consoles are disabled in this
candidate. This does not necessarily suppress ROM messages, panic output,
application USB diagnostics, LCD content or other interfaces. Review those
separately. No production provisioning or restricted transport is implied
by the SDK configuration.

## Read-only configuration check

Only after a separate reviewed build has produced a resolved configuration:

```sh
python tools/check_security_config.py /path/to/sdkconfig --rom-policy secure
```

The other explicit comparison is `--rom-policy disabled`. This command
does not set any options or touch a connected device. It checks text
symbols and refuses conflicting choices; it does not establish that SDK
resolution, compilation, signing, eFuse programming, hardware recovery,
or access policy succeeded. An omitted hidden Kconfig boolean is treated
as not enabled for this text comparison. The pinned version must be
verified independently from build evidence.

The tests construct synthetic resolved settings to check required flags,
forbidden flags, conflicting ROM choices, duplicate entries and numeric
offset representation. No SDK configuration resolution is performed
in these tests. Run `python tests/test_security_config_contract.py`.

## Physical evidence gates

Before generating a security-enabled image, approve the HMAC/eFuse
provisioning order, signing root allocation, flash encryption key
scheme, signed update/recovery path, and access policy. Use separate
sacrificial Waveshare and original T-Dongle-S3 units. Record board revision,
resolved configuration and image SHA-256, read-only pre/post fuse summaries,
signed image rejection, allowed recovery path, power interruptions,
NVS failure behavior, and the outcome of every test. Do not record
private keys or credentials. The detailed
[production acceptance matrix](PRODUCTION_ACCEPTANCE.md) remains NOT RUN.

No physical access, eFuse results, SDK resolution of this contract or
security-enabled compilation is claimed. The next implementation step is
an isolated build-only configuration exercise after the reversible OTA and
key/enrollment dependencies have been evaluated. See
[production security](PRODUCTION_SECURITY.md).
