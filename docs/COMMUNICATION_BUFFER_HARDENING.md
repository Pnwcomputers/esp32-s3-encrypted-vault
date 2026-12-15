# Transient communication buffer hardening

This change addresses identified copies of plaintext and bearer tokens in
the existing wired file protocol and web authentication code. It does not
change the USB descriptors, unlock policy, radio enrollment, or encryption
format.

## Source evidence

The repository's `vault_secure_zero` in
[vault_crypto.c](../firmware/main/vault_crypto.c) uses volatile byte writes.
This change applies it to the allocated response frame (including timeout),
file-list allocations, download plaintext and response allocations, upload
filename stack copy, receive callback scratch, consumed receive ring bytes,
vacated stream-buffer suffix, stream buffer on normal task exit, and
diagnostics buffer. Web token checking clears its transient supplied token
on success or rejection after reading it.

The pinned ESP-IDF v5.5.5
[ring buffer header](https://github.com/espressif/esp-idf/blob/v5.5.5/components/esp_ringbuf/include/freertos/ringbuf.h)
defines the byte-buffer receive/return ownership. Its
[implementation](https://github.com/espressif/esp-idf/blob/v5.5.5/components/esp_ringbuf/ringbuf.c)
advances the free pointer on return; the received byte region is not
released before return. Wipe the copied region before returning it.
Do not modify bytes beyond the returned size.

The shared stream compaction helper moves the unread suffix and erases
only the vacated bytes. The native crypto regression exercises actual
`vault_secure_zero` and verifies retained bytes, erased bytes, full
discard and invalid/zero-length requests. Existing protocol and web
tests still run. Target builds and actual CDC timing must be checked.
These host tests do not execute the real USB receive worker or DMA.

## Remaining interface and memory work

- USB host and TinyUSB internal queues can retain copies. Unconsumed
  ring-buffer data on abrupt termination, USB MSC caches, task registers,
  LCD copies, PSRAM and crash data have not been comprehensively cleared.
  Locking cannot remove plaintext already copied to a host.
- Web authentication still uses the existing HTTP/WPA2 design, and BLE
  enrollment and USB service authorization are unchanged. This is not
  TLS, a restricted service profile or proof of disabled-interface behavior.
- A separate restricted profile must preserve an authorized enrollment
  and maintenance path before disabling Wi-Fi, BLE or CDC. The existing
  CDC initialization also installs the USB stack used by MSC, so simply
  skipping CDC initialization can affect mass storage; audit the actual
  driver and descriptors before splitting those services.
- Verify on both boards using disposable data: fragmented uploads,
  malformed frames, allocation failures where testable, timeout, disconnect,
  lock/eject, re-enumeration and combined USB/radio load. Record throughput,
  stack watermark, internal heap minimum and observed canary locations.
  No physical results are claimed.

See [production acceptance](PRODUCTION_ACCEPTANCE.md) for remaining
access-policy and memory tests.
