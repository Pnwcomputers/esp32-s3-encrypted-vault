# 🔒 Security Policy

## Status

This is a **development build for disposable test data**. It has not had an
independent security audit, and several protections are knowingly missing
(device-bound keys, HTTPS, Secure Boot, flash encryption). The unlock retry
counter is kept in NVS since 1.2.0, but someone who can reflash or erase the chip
can reset it.
These are listed in [`docs/THREAT_MODEL.md`](https://github.com/Pnwcomputers/esp32-s3-encrypted-vault/blob/main/docs/THREAT_MODEL.md) and the README
roadmap. They're known limitations, so there's no need to report them as
vulnerabilities.

## Supported versions

| Version | Supported |
|---------|-----------|
| 1.2.x (latest release) | ✅ |
| 1.1.x and earlier | ❌ |

Fixes land on `main` and in the next 1.2.x release. Please test against the
[latest release](https://github.com/Pnwcomputers/esp32-s3-encrypted-vault/releases/latest)
or `main` before reporting.

## Reporting a vulnerability

**Please don't open a public issue.** Instead, email
**[pnwcomputers@pm.me](mailto:pnwcomputers@pm.me)**.

Please include:

- The commit you tested and your board revision
- What an attacker needs (Wi-Fi range, USB access, a copied card, etc.)
- Steps to reproduce, or a proof of concept if it's safe to share
- The impact you observed

This project is maintained by one person at Pacific Northwest Computers. Reports are
read and handled as quickly as possible, but there is no guaranteed response time.
You'll be kept informed of progress and credited in the changelog if you'd like. Please give us reasonable time to ship a fix before public
disclosure.

## In scope

- Authentication or lock bypass (web portal, USB CDC, USB drive)
- Plaintext or key material exposure on the card, over USB or over Wi-Fi
- Memory-safety bugs in firmware request parsing or storage code
- Failures of AES-GCM authentication checks to fail closed
- Secrets not being scrubbed after lock

## Out of scope

- The limitations already documented in `docs/THREAT_MODEL.md` (for example offline
  guessing of a short PIN from a copied card)
- Physical attacks such as probing, fault injection and side channels
- Attacks that need malicious firmware already flashed on the device
