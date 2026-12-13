#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include "esp_err.h"
#define VAULT_DRIVE_BLOCK_SIZE 4096U
uint32_t vault_drive_sector_count(void);
/* All calls require the vault runtime gate. No physical SD sectors are exposed. */
esp_err_t vault_drive_open(const uint8_t key[32], bool create);
esp_err_t vault_drive_create_step(void);
/* Writes are cached in RAM; flush commits them durably. Close flushes first. */
esp_err_t vault_drive_flush(void);
bool vault_drive_dirty(void);
/* Last storage failure stage, retained across close for troubleshooting. */
const char *vault_drive_last_error(void);
/* Records why a drive open was refused before vault_drive_open ran.
 * stage must be a string literal. */
void vault_drive_note_error(const char *stage);
void vault_drive_close(void);
bool vault_drive_ready(void);
bool vault_drive_creating(void);
bool vault_drive_exists(void);
/* Write block: while set, vault_drive_write fails with ESP_ERR_NOT_SUPPORTED.
 * Cleared whenever the drive closes. */
void vault_drive_set_read_only(bool read_only);
bool vault_drive_read_only(void);
unsigned vault_drive_progress(void);
esp_err_t vault_drive_read(uint64_t offset, void *data, size_t size);
esp_err_t vault_drive_write(uint64_t offset, const void *data, size_t size);

/* Background commit. Without it, a full write cache is committed inside the
 * USB write callback and the host stalls for the whole commit. With it, the
 * full cache is handed to a committer task and the host keeps writing into a
 * second cache meanwhile; it only waits if that cache also fills first.
 *
 * Callers of every other vault_drive_* function hold the runtime gate. The
 * committer never takes the gate: it calls vault_drive_commit_run(), which
 * takes only the drive's I/O lock. Gate, then I/O lock is the only order.
 * lock/unlock: the I/O lock (a mutex). kick: wake the committer.
 * wait: block until the committer finishes a commit_run (spurious returns
 * are fine; the caller rechecks). Set once, before the first open. */
typedef struct {
    void (*lock)(void);
    void (*unlock)(void);
    void (*kick)(void);
    void (*wait)(void);
} vault_drive_async_t;
void vault_drive_set_async(const vault_drive_async_t *ops);
/* Committer task body: commits the handed-off cache, if any. */
void vault_drive_commit_run(void);
/* Idle flush: hands cached writes to the committer (or commits them inline
 * without one), collects a finished background commit and reports its
 * failure. Never waits for a commit in progress. */
esp_err_t vault_drive_idle_flush(void);

/* Read-ahead. TinyUSB asks for the next chunk of a READ only after the last
 * one has been sent, so a synchronous read never overlaps the SD read and
 * decryption with the USB transfer. With a prefetch task, a sequential read
 * kicks it to decrypt the following blocks into RAM under the I/O lock while
 * the host is still receiving; the next callback then only copies them.
 * Needs vault_drive_set_async (for the lock). kick wakes the task, which
 * calls vault_drive_prefetch_run(). Any write stops read-ahead. Set once,
 * before the first open. */
void vault_drive_set_prefetch(void (*kick)(void));
void vault_drive_prefetch_run(void);

/* Cumulative timings since the drive was opened, for diagnostics. */
typedef struct {
    uint32_t commits, commit_blocks;   /* commits and data blocks committed */
    uint32_t commit_ms, encrypt_ms, journal_ms, apply_ms; /* totals per phase */
    uint32_t last_commit_ms, max_commit_ms;
    uint32_t waits, wait_ms;           /* host writes that waited for a commit */
    uint32_t cache_blocks;             /* blocks per write cache */
    bool background;                   /* second cache allocated, commits overlap USB */
    uint32_t cluster_bytes, fat_kib, segments; /* volume geometry */
    bool aligned;                      /* clusters start on 4 KiB block boundaries */
    uint32_t ahead_cap;                /* read-ahead window in blocks (0 = none yet) */
    uint32_t ahead_blocks, ahead_hits; /* blocks decrypted ahead, reads served from them */
} vault_drive_stats_t;
void vault_drive_get_stats(vault_drive_stats_t *out);
