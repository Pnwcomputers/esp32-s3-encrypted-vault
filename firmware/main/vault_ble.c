#include "vault_ble.h"
#include "vault_msc.h"
#include "vault_pq.h"
#include "vault_drive.h"
#include "vault_runtime.h"
#include "vault_storage.h"
#include "vault_web.h"
#include "status_led.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "host/ble_att.h"
#include "host/ble_gap.h"
#include "host/ble_gatt.h"
#include "host/ble_hs.h"
#include "host/ble_sm.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include <stdatomic.h>
#include <string.h>

#if CONFIG_BT_NIMBLE_SM_SC_ONLY != 1 || !defined(CONFIG_BT_NIMBLE_SM_SC) || \
    defined(CONFIG_BT_NIMBLE_SM_LEGACY) || defined(CONFIG_BT_NIMBLE_SM_SC_DEBUG_KEYS)
#error "Vault BLE unlock requires production LE Secure Connections only"
#endif

#define TAG "vault_ble"
#define VAULT_UUID(n) BLE_UUID128_INIT(0xa1, 0x46, 0x61, 0x77, 0xe1, 0x5f, 0xa2, 0xa8, \
                                      0x2d, 0x48, 0x55, 0xbc, n, 0x10, 0x9c, 0x39)
static const ble_uuid128_t service_uuid = VAULT_UUID(0x00);
#if CONFIG_VAULT_BLE_LEGACY_PIN_UNLOCK
static const ble_uuid128_t command_uuid = VAULT_UUID(0x01);
#endif
static const ble_uuid128_t status_uuid = VAULT_UUID(0x02);
static const ble_uuid128_t pq_uuid = VAULT_UUID(0x03);

enum result {
    IDLE, PENDING, EXPORTED, BAD_PIN, RETRY_LATER, NO_DRIVE, STORAGE_ERROR, EJECT_FIRST,
    SEALED_REQUEST_INVALID
};
static atomic_int s_result = IDLE;
static atomic_int s_passkey = -1;
static atomic_bool s_discoverable = true; /* Advertise while the vault is locked. */
static atomic_bool s_synced;              /* NimBLE host ready. */
static atomic_bool s_connected;
static bool s_submitted; /* Owned by the NimBLE host. */
static uint8_t s_addr_type;
static TaskHandle_t s_worker;
static struct {
    bool read_only;
    char pin[64];
} s_request;

/* Post-quantum sealed unlock (docs/POST_QUANTUM.md). The phone asks for a
 * fresh ML-KEM-768 key pair, reads its encapsulation key in fragments, then
 * writes the sealed request in fragments. Every fragment fits one ATT PDU at
 * the required MTU, so no long reads/writes or prepare queues are involved. */
#define PQ_FRAGMENT 200
#define PQ_MIN_MTU 247
#define PQ_EK_FRAGMENTS ((VAULT_MLKEM768_PUBLICKEYBYTES + PQ_FRAGMENT - 1) / PQ_FRAGMENT)
#define PQ_REQ_FRAGMENTS ((VAULT_PQ_REQUEST_SIZE + PQ_FRAGMENT - 1) / PQ_FRAGMENT)
#define PQ_READ_HEADER (2 + VAULT_PQ_KEY_ID_SIZE + 2)
_Static_assert(PQ_READ_HEADER + PQ_FRAGMENT < PQ_MIN_MTU - 1, "fragment read must not need Read Blob");
_Static_assert(2 + PQ_FRAGMENT <= PQ_MIN_MTU - 3, "fragment write must fit one ATT Write Request");

enum pq_op { PQ_OP_OFFER = 0x01, PQ_OP_REQUEST = 0x02 };
enum pq_state { PQ_NONE, PQ_GENERATING, PQ_READY, PQ_USED, PQ_FAILED };
/* Application ATT errors (0x80-0x9F) returned by the PQ characteristic. */
enum {
    PQ_ATT_MTU_TOO_SMALL = 0x80, PQ_ATT_BUSY = 0x81, PQ_ATT_SEQUENCE = 0x82, PQ_ATT_NO_OFFER = 0x83
};
enum worker_bits { WORK_PQ_KEYGEN = 1u << 0, WORK_PQ_OPEN = 1u << 1, WORK_UNLOCK = 1u << 2 };

static SemaphoreHandle_t s_pq_lock;
static struct {
    uint8_t state;
    uint32_t generation;           /* Bumped by every new offer and disconnect. */
    vault_pq_offer_t *offer;       /* Heap, wiped before free. */
    uint8_t read_index;            /* Next encapsulation-key fragment to read. */
    uint8_t rx_next;               /* Next request fragment expected. */
    uint8_t rx[VAULT_PQ_REQUEST_SIZE];
} s_pq;

void ble_store_config_init(void);

int32_t vault_ble_passkey(void) { return atomic_load(&s_passkey); }

static enum result unlock_and_export(void) {
    if (!vault_storage_is_ready() || !vault_storage_is_provisioned()) return STORAGE_ERROR;
    if (!vault_runtime_auth_allowed()) return RETRY_LATER;
    if (!vault_runtime_auth_begin()) return STORAGE_ERROR;

    int64_t started = esp_timer_get_time();
    bool was_locked = !vault_storage_is_unlocked();
    esp_err_t err = vault_storage_unlock(s_request.pin);
    int64_t authenticated = esp_timer_get_time();
    if (err != ESP_OK) {
        (void)vault_runtime_auth_result(false);
        if (err == ESP_ERR_INVALID_STATE) {
            vault_status_led_set_state(VAULT_LED_AUTH_FAILURE);
            return BAD_PIN;
        }
        return STORAGE_ERROR;
    }
    if (!vault_runtime_auth_result(true)) {
        if (was_locked) vault_storage_lock();
        return STORAGE_ERROR;
    }
    if (was_locked) vault_web_revoke_session();
    vault_runtime_touch();
    vault_status_led_set_state(VAULT_LED_AUTH_SUCCESS);

    /* Provisioning a new multi-gigabyte image still requires the web UI. */
    if (!vault_drive_exists()) {
        if (was_locked) vault_storage_lock();
        return NO_DRIVE;
    }
    err = vault_msc_connect(s_request.read_only);
    ESP_LOGI(TAG, "Vault authentication %lld ms, USB export preparation %lld ms (err %d)",
             (long long)((authenticated - started) / 1000),
             (long long)((esp_timer_get_time() - authenticated) / 1000), (int)err);
    if (err == ESP_ERR_NOT_SUPPORTED) return EJECT_FIRST;
    if (err != ESP_OK && was_locked) vault_storage_lock();
    return err == ESP_OK ? EXPORTED : STORAGE_ERROR;
}

/* Secrets prefer internal RAM; PSRAM only if internal RAM is exhausted. */
static void *secret_alloc(size_t size) {
    void *p = heap_caps_malloc(size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    return p ? p : heap_caps_malloc(size, MALLOC_CAP_8BIT);
}

static void offer_free(vault_pq_offer_t *offer) {
    if (!offer) return;
    vault_pq_offer_wipe(offer);
    heap_caps_free(offer);
}

/* Caller holds s_pq_lock. Ends any offer and erases a partial request. */
static void pq_reset_locked(uint8_t state) {
    offer_free(s_pq.offer);
    s_pq.offer = NULL;
    s_pq.state = state;
    s_pq.generation++;
    s_pq.read_index = 0;
    s_pq.rx_next = 0;
    vault_secure_zero(s_pq.rx, sizeof(s_pq.rx));
}

static void pq_keygen(void) {
    xSemaphoreTake(s_pq_lock, portMAX_DELAY);
    uint32_t generation = s_pq.generation;
    bool wanted = s_pq.state == PQ_GENERATING;
    xSemaphoreGive(s_pq_lock);
    if (!wanted) return;

    int64_t started = esp_timer_get_time();
    vault_pq_offer_t *offer = secret_alloc(sizeof(*offer));
    esp_err_t err = offer ? vault_pq_offer_create(offer) : ESP_ERR_NO_MEM;
    ESP_LOGI(TAG, "ML-KEM-768 key pair %s in %lld ms", err == ESP_OK ? "ready" : "failed",
             (long long)((esp_timer_get_time() - started) / 1000));

    xSemaphoreTake(s_pq_lock, portMAX_DELAY);
    if (s_pq.generation == generation && s_pq.state == PQ_GENERATING) {
        s_pq.state = err == ESP_OK ? PQ_READY : PQ_FAILED;
        s_pq.offer = err == ESP_OK ? offer : NULL;
        offer = err == ESP_OK ? NULL : offer;
    }
    xSemaphoreGive(s_pq_lock);
    offer_free(offer); /* Failed, or superseded while generating. */
}

/* Opens the sealed request into s_request. The key pair is consumed whatever
 * the outcome, so each one decrypts at most one request. */
static enum result pq_open(void) {
    xSemaphoreTake(s_pq_lock, portMAX_DELAY);
    vault_pq_offer_t *offer = s_pq.offer;
    s_pq.offer = NULL;
    uint8_t *request = secret_alloc(VAULT_PQ_REQUEST_SIZE);
    if (request) memcpy(request, s_pq.rx, VAULT_PQ_REQUEST_SIZE);
    vault_secure_zero(s_pq.rx, sizeof(s_pq.rx));
    s_pq.rx_next = 0;
    xSemaphoreGive(s_pq_lock);

    /* No offer: the link dropped after the last fragment and took the key
     * pair with it. */
    esp_err_t err = !offer ? ESP_ERR_INVALID_STATE : !request ? ESP_ERR_NO_MEM : ESP_OK;
    if (err == ESP_OK) {
        int64_t started = esp_timer_get_time();
        err = vault_pq_open(offer, request, VAULT_PQ_REQUEST_SIZE, &s_request.read_only, s_request.pin);
        ESP_LOGI(TAG, "Sealed request %s in %lld ms", err == ESP_OK ? "opened" : "rejected",
                 (long long)((esp_timer_get_time() - started) / 1000));
    }
    offer_free(offer);
    if (request) {
        vault_secure_zero(request, VAULT_PQ_REQUEST_SIZE);
        heap_caps_free(request);
    }
    if (err == ESP_OK) return unlock_and_export();
    return err == ESP_ERR_NO_MEM ? STORAGE_ERROR : SEALED_REQUEST_INVALID;
}

static void unlock_worker(void *arg) {
    (void)arg;
    for (;;) {
        uint32_t work = 0;
        xTaskNotifyWait(0, UINT32_MAX, &work, portMAX_DELAY);
        if (work & WORK_PQ_KEYGEN) pq_keygen();
        if (!(work & (WORK_PQ_OPEN | WORK_UNLOCK))) continue;
        vault_runtime_enter();
        vault_runtime_poll();
        enum result result = (work & WORK_PQ_OPEN) ? pq_open() : unlock_and_export();
        vault_secure_zero(s_request.pin, sizeof(s_request.pin));
        vault_runtime_leave();
        UBaseType_t free_stack = uxTaskGetStackHighWaterMark(NULL);
        ESP_LOGD(TAG, "Unlock worker stack headroom %u bytes", (unsigned)free_stack);
        atomic_store(&s_result, result);
    }
}

static bool link_secure(uint16_t conn) {
    struct ble_gap_conn_desc desc;
    return !ble_gap_conn_find(conn, &desc) && desc.sec_state.encrypted &&
           desc.sec_state.authenticated && desc.sec_state.key_size == 16;
}

/* Read: state u8, fragment count u8, key ID[8], fragment index u8, fragment
 * length u8, then the fragment while READY. Each read returns the next
 * fragment; an OFFER write starts again from fragment 0. */
static int pq_read(struct ble_gatt_access_ctxt *ctxt) {
    uint8_t out[PQ_READ_HEADER + PQ_FRAGMENT] = {0};
    size_t len = PQ_READ_HEADER;
    xSemaphoreTake(s_pq_lock, portMAX_DELAY);
    out[0] = s_pq.state;
    out[1] = PQ_EK_FRAGMENTS;
    if (s_pq.state == PQ_READY && s_pq.offer) {
        memcpy(out + 2, s_pq.offer->key_id, VAULT_PQ_KEY_ID_SIZE);
        uint8_t index = s_pq.read_index;
        size_t offset = (size_t)index * PQ_FRAGMENT;
        size_t n = 0;
        if (offset < VAULT_MLKEM768_PUBLICKEYBYTES) {
            n = VAULT_MLKEM768_PUBLICKEYBYTES - offset;
            if (n > PQ_FRAGMENT) n = PQ_FRAGMENT;
            memcpy(out + PQ_READ_HEADER, s_pq.offer->ek + offset, n);
            s_pq.read_index++;
        }
        out[2 + VAULT_PQ_KEY_ID_SIZE] = index;
        out[3 + VAULT_PQ_KEY_ID_SIZE] = (uint8_t)n;
        len += n;
    }
    xSemaphoreGive(s_pq_lock);
    return os_mbuf_append(ctxt->om, out, len) ? BLE_ATT_ERR_INSUFFICIENT_RES : 0;
}

/* Write: OFFER (one byte), or REQUEST: op, fragment index, fragment bytes. */
static int pq_write(struct ble_gatt_access_ctxt *ctxt) {
    uint8_t data[2 + PQ_FRAGMENT];
    size_t length = OS_MBUF_PKTLEN(ctxt->om);
    if (length < 1 || length > sizeof(data)) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    if (os_mbuf_copydata(ctxt->om, 0, length, data)) return BLE_ATT_ERR_UNLIKELY;
    if (atomic_load(&s_result) == PENDING) {
        vault_secure_zero(data, sizeof(data));
        return PQ_ATT_BUSY;
    }

    int rc = 0;
    bool keygen = false, open = false;
    xSemaphoreTake(s_pq_lock, portMAX_DELAY);
    if (data[0] == PQ_OP_OFFER && length == 1) {
        pq_reset_locked(PQ_GENERATING);
        keygen = true;
    } else if (data[0] == PQ_OP_REQUEST && length >= 3) {
        uint8_t index = data[1];
        size_t n = length - 2, offset = (size_t)index * PQ_FRAGMENT;
        size_t expected = VAULT_PQ_REQUEST_SIZE - offset < PQ_FRAGMENT ?
                          VAULT_PQ_REQUEST_SIZE - offset : PQ_FRAGMENT;
        if (s_pq.state != PQ_READY || !s_pq.offer) {
            rc = PQ_ATT_NO_OFFER;
        } else if (index != s_pq.rx_next || index >= PQ_REQ_FRAGMENTS || n != expected) {
            /* Out of order, duplicate or wrong size: drop the partial request. */
            s_pq.rx_next = 0;
            vault_secure_zero(s_pq.rx, sizeof(s_pq.rx));
            rc = PQ_ATT_SEQUENCE;
        } else {
            memcpy(s_pq.rx + offset, data + 2, n);
            s_pq.rx_next++;
            if (s_pq.rx_next == PQ_REQ_FRAGMENTS) {
                s_pq.state = PQ_USED;
                open = true;
            }
        }
    } else {
        rc = BLE_ATT_ERR_UNLIKELY;
    }
    xSemaphoreGive(s_pq_lock);
    vault_secure_zero(data, sizeof(data));

    if (keygen) xTaskNotify(s_worker, WORK_PQ_KEYGEN, eSetBits);
    if (open) {
        s_submitted = true;
        atomic_store(&s_result, PENDING);
        xTaskNotify(s_worker, WORK_PQ_OPEN, eSetBits);
    }
    return rc;
}

static int access_vault(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg) {
    (void)attr;
    (void)arg;
    if (!link_secure(conn)) return BLE_ATT_ERR_INSUFFICIENT_AUTHEN;

    if (ble_uuid_cmp(ctxt->chr->uuid, &pq_uuid.u) == 0) {
        if (ble_att_mtu(conn) < PQ_MIN_MTU) return PQ_ATT_MTU_TOO_SMALL;
        return ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR ? pq_read(ctxt) : pq_write(ctxt);
    }

    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        uint8_t result = s_submitted ? atomic_load(&s_result) : IDLE;
        return os_mbuf_append(ctxt->om, &result, sizeof(result)) ? BLE_ATT_ERR_INSUFFICIENT_RES : 0;
    }

#if CONFIG_VAULT_BLE_LEGACY_PIN_UNLOCK
    /* Legacy plaintext PIN write, protected only by the LE Secure
     * Connections link (P-256 ECDH). Disabled by default. */
    size_t length = OS_MBUF_PKTLEN(ctxt->om);
    if (length < 2 || length > 64) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    if (atomic_load(&s_result) == PENDING) return BLE_ATT_ERR_INSUFFICIENT_RES;
    uint8_t data[64];
    if (os_mbuf_copydata(ctxt->om, 0, length, data)) {
        vault_secure_zero(data, sizeof(data));
        return BLE_ATT_ERR_UNLIKELY;
    }
    if (data[0] > 1 || memchr(data + 1, 0, length - 1)) {
        vault_secure_zero(data, sizeof(data));
        return BLE_ATT_ERR_UNLIKELY;
    }
    s_request.read_only = data[0] == 1;
    memcpy(s_request.pin, data + 1, length - 1);
    s_request.pin[length - 1] = 0;
    vault_secure_zero(data, sizeof(data));
    s_submitted = true;
    atomic_store(&s_result, PENDING);
    xTaskNotify(s_worker, WORK_UNLOCK, eSetBits);
    return 0;
#else
    return BLE_ATT_ERR_WRITE_NOT_PERMITTED;
#endif
}

static const struct ble_gatt_svc_def services[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &service_uuid.u,
        .characteristics = (const struct ble_gatt_chr_def[]) {
#if CONFIG_VAULT_BLE_LEGACY_PIN_UNLOCK
            {.uuid = &command_uuid.u, .access_cb = access_vault,
             .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_AUTHEN, .min_key_size = 16},
#endif
            {.uuid = &status_uuid.u, .access_cb = access_vault,
             .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_AUTHEN, .min_key_size = 16},
            {.uuid = &pq_uuid.u, .access_cb = access_vault,
             .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_AUTHEN |
                      BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_AUTHEN, .min_key_size = 16},
            {0}
        },
    },
    {0}
};

static int gap_event(struct ble_gap_event *event, void *arg);
static void advertise(void) {
    if (!atomic_load(&s_discoverable) || atomic_load(&s_connected) || ble_gap_adv_active()) return;
    struct ble_hs_adv_fields fields = {
        .flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP,
        .uuids128 = &service_uuid, .num_uuids128 = 1, .uuids128_is_complete = 1,
    };
    struct ble_gap_adv_params params = {
        .conn_mode = BLE_GAP_CONN_MODE_UND, .disc_mode = BLE_GAP_DISC_MODE_GEN,
    };
    int rc = ble_gap_adv_set_fields(&fields);
    if (!rc) rc = ble_gap_adv_start(s_addr_type, NULL, BLE_HS_FOREVER, &params, gap_event, NULL);
    if (rc && rc != BLE_HS_EALREADY) ESP_LOGW(TAG, "BLE advertising failed (%d)", rc);
}

static int gap_event(struct ble_gap_event *event, void *arg) {
    (void)arg;
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        s_submitted = false;
        atomic_store(&s_connected, event->connect.status == 0);
        xSemaphoreTake(s_pq_lock, portMAX_DELAY);
        pq_reset_locked(PQ_NONE);
        xSemaphoreGive(s_pq_lock);
        if (event->connect.status) {
            advertise();
        } else {
            int rc = ble_gap_security_initiate(event->connect.conn_handle);
            if (rc && rc != BLE_HS_EALREADY)
                ble_gap_terminate(event->connect.conn_handle, BLE_ERR_REM_USER_CONN_TERM);
        }
        break;
    case BLE_GAP_EVENT_PASSKEY_ACTION:
        if (event->passkey.params.action == BLE_SM_IOACT_DISP) {
            struct ble_sm_io io = {.action = BLE_SM_IOACT_DISP, .passkey = esp_random() % 1000000};
            atomic_store(&s_passkey, (int)io.passkey);
            if (ble_sm_inject_io(event->passkey.conn_handle, &io))
                ble_gap_terminate(event->passkey.conn_handle, BLE_ERR_REM_USER_CONN_TERM);
        }
        break;
    case BLE_GAP_EVENT_ENC_CHANGE:
        atomic_store(&s_passkey, -1);
        if (event->enc_change.status)
            ble_gap_terminate(event->enc_change.conn_handle, BLE_ERR_REM_USER_CONN_TERM);
        break;
    case BLE_GAP_EVENT_REPEAT_PAIRING:
        return BLE_GAP_REPEAT_PAIRING_IGNORE;
    case BLE_GAP_EVENT_DISCONNECT:
        atomic_store(&s_passkey, -1);
        atomic_store(&s_connected, false);
        /* An unused key pair or partial request never outlives its link. */
        xSemaphoreTake(s_pq_lock, portMAX_DELAY);
        pq_reset_locked(PQ_NONE);
        xSemaphoreGive(s_pq_lock);
        advertise();
        break;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        advertise();
        break;
    default:
        break;
    }
    return 0;
}

static void on_sync(void) {
    if (ble_hs_util_ensure_addr(0) == 0 && ble_hs_id_infer_auto(0, &s_addr_type) == 0) {
        atomic_store(&s_synced, true);
        advertise();
    }
}

void vault_ble_set_discoverable(bool discoverable) {
    if (atomic_exchange(&s_discoverable, discoverable) == discoverable || !atomic_load(&s_synced)) return;
    if (discoverable) advertise();
    else if (ble_gap_adv_active()) ble_gap_adv_stop();
}

static void host_task(void *arg) {
    (void)arg;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

esp_err_t vault_ble_start(void) {
    if (!s_pq_lock && !(s_pq_lock = xSemaphoreCreateMutex())) return ESP_ERR_NO_MEM;
    esp_err_t err = nimble_port_init();
    if (err != ESP_OK) return err;
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.sm_io_cap = BLE_HS_IO_DISPLAY_ONLY;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    if (ble_svc_gap_device_name_set("ESP32 Vault") || ble_gatts_count_cfg(services) ||
        ble_gatts_add_svcs(services)) {
        nimble_port_deinit();
        return ESP_FAIL;
    }
    /* ML-KEM keeps its large temporaries on the heap (components/mlkem_native);
     * the extra 4 KiB covers its remaining stack frames on Xtensa. */
    if (xTaskCreate(unlock_worker, "vault_ble_unlock", 12288, NULL, 4, &s_worker) != pdPASS) {
        nimble_port_deinit();
        return ESP_ERR_NO_MEM;
    }
    ble_store_config_init();
    nimble_port_freertos_init(host_task);
    return ESP_OK;
}
