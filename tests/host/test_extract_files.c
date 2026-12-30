/* Writes a card with the real vault_storage.c for tests/test_extract_vault_files.py.
 *   create <pin>            set up a vault, create a recovery key and print it
 *   upload <pin> <file>...  store each file under its own name
 *   delete <pin> <name>     delete a stored file
 *   change <old> <new>      change the PIN */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vault_recovery.h"
#include "vault_storage.h"

static void upload(const char *path) {
    const char *name = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;
    FILE *in = fopen(path, "rb");
    assert(in && fseek(in, 0, SEEK_END) == 0);
    long size = ftell(in);
    rewind(in);
    uint8_t id[VAULT_FILE_ID_SIZE], buf[VAULT_CHUNK_SIZE];
    assert(vault_storage_upload_begin(name, (uint64_t)size, id) == ESP_OK);
    uint32_t chunk = 0;
    do {
        size_t n = fread(buf, 1, sizeof(buf), in);
        assert(vault_storage_upload_chunk(id, chunk++, buf, n) == ESP_OK);
    } while ((long)chunk * VAULT_CHUNK_SIZE < size);
    assert(vault_storage_upload_commit(id) == ESP_OK);
    fclose(in);
}

int main(int argc, char **argv) {
    assert(argc >= 3 && vault_storage_init() == ESP_OK);
    if (!strcmp(argv[1], "create")) {
        char code[VAULT_RECOVERY_CODE_BUF], key_id[VAULT_RECOVERY_ID_BUF];
        assert(vault_storage_create(argv[2]) == ESP_OK);
        assert(vault_storage_recovery_create(code, key_id) == ESP_OK);
        puts(code);
    } else {
        assert(argc >= 4 && vault_storage_unlock(argv[2]) == ESP_OK);
        if (!strcmp(argv[1], "upload")) {
            for (int i = 3; i < argc; i++) upload(argv[i]);
        } else if (!strcmp(argv[1], "delete")) {
            uint8_t id[VAULT_FILE_ID_SIZE];
            assert(vault_storage_find_by_name(argv[3], id) == ESP_OK && vault_storage_delete_file(id) == ESP_OK);
        } else {
            assert(!strcmp(argv[1], "change") && vault_storage_change_pin(argv[2], argv[3]) == ESP_OK);
        }
    }
    vault_storage_lock();
    return 0;
}
