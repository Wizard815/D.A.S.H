#include <string.h>
#include "esp_log.h"
#include "esp_random.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "link_ble.h"
#include "link_frame.h"

static const char *TAG = "link";
static const char NAME[] = "DASH Watch";

// 6a7c02NN-4a1e-4d4b-9a54-44415348aa02, little end first
#define WATCH_UUID(n) BLE_UUID128_INIT(0x02, 0xaa, 0x48, 0x53, 0x41, 0x44, 0x54, 0x9a, \
                                       0x4b, 0x4d, 0x1e, 0x4a, (n), 0x02, 0x7c, 0x6a)
static const ble_uuid128_t SERVICE = WATCH_UUID(0x01), TO_WATCH = WATCH_UUID(0x02), FROM_WATCH = WATCH_UUID(0x03);

static link_ble_callbacks_t cb;
static uint16_t conn = BLE_HS_CONN_HANDLE_NONE;
static uint16_t from_handle;
static uint8_t own_addr_type;

void ble_store_config_init(void);
static void advertise(void);

static int on_access(uint16_t handle, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg) {
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) return BLE_ATT_ERR_UNLIKELY;
    char text[LINK_FRAME_MAX + 1];
    uint16_t len = 0;
    if (OS_MBUF_PKTLEN(ctxt->om) > LINK_FRAME_MAX || ble_hs_mbuf_to_flat(ctxt->om, text, LINK_FRAME_MAX, &len) != 0) {
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }
    text[len] = 0;
    cb.frame(text);
    return 0;
}

static const struct ble_gatt_svc_def services[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &SERVICE.u,
        .characteristics = (struct ble_gatt_chr_def[]){
            // writing needs an encrypted link made with the passkey
            {.uuid = &TO_WATCH.u, .access_cb = on_access,
             .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_ENC | BLE_GATT_CHR_F_WRITE_AUTHEN},
            {.uuid = &FROM_WATCH.u, .access_cb = on_access, .val_handle = &from_handle,
             .flags = BLE_GATT_CHR_F_NOTIFY},
            {0},
        },
    },
    {0},
};

static bool secure(uint16_t handle) {
    struct ble_gap_conn_desc desc;
    return ble_gap_conn_find(handle, &desc) == 0 && desc.sec_state.encrypted && desc.sec_state.authenticated;
}

bool link_ble_send(const char *frame) {
    if (conn == BLE_HS_CONN_HANDLE_NONE || !secure(conn)) return false;   // nothing leaves an unpaired link
    struct os_mbuf *om = ble_hs_mbuf_from_flat(frame, strlen(frame));
    return om != NULL && ble_gatts_notify_custom(conn, from_handle, om) == 0;
}

static int on_gap(struct ble_gap_event *event, void *arg) {
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) conn = event->connect.conn_handle;
        else advertise();
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        conn = BLE_HS_CONN_HANDLE_NONE;
        cb.passkey(0);
        advertise();
        break;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        advertise();
        break;
    case BLE_GAP_EVENT_PASSKEY_ACTION:
        if (event->passkey.params.action == BLE_SM_IOACT_DISP) {
            struct ble_sm_io io = {.action = BLE_SM_IOACT_DISP, .passkey = 100000 + esp_random() % 900000};
            cb.passkey(io.passkey);
            ble_sm_inject_io(event->passkey.conn_handle, &io);
        }
        break;
    case BLE_GAP_EVENT_ENC_CHANGE:
        cb.passkey(0);
        break;
    case BLE_GAP_EVENT_REPEAT_PAIRING: {
        // the phone forgot us: drop the old bond and pair again, with a new code
        struct ble_gap_conn_desc desc;
        if (ble_gap_conn_find(event->repeat_pairing.conn_handle, &desc) == 0) {
            ble_store_util_delete_peer(&desc.peer_id_addr);
        }
        return BLE_GAP_REPEAT_PAIRING_RETRY;
    }
    case BLE_GAP_EVENT_SUBSCRIBE:
        if (event->subscribe.attr_handle == from_handle && event->subscribe.cur_notify) cb.subscribed();
        break;
    default:
        break;
    }
    return 0;
}

static void advertise(void) {
    struct ble_hs_adv_fields fields = {
        .flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP,
        .uuids128 = (ble_uuid128_t *)&SERVICE, .num_uuids128 = 1, .uuids128_is_complete = 1,
    };
    struct ble_hs_adv_fields response = {.name = (uint8_t *)NAME, .name_len = strlen(NAME), .name_is_complete = 1};
    struct ble_gap_adv_params params = {
        .conn_mode = BLE_GAP_CONN_MODE_UND, .disc_mode = BLE_GAP_DISC_MODE_GEN,
        .itvl_min = BLE_GAP_ADV_ITVL_MS(500), .itvl_max = BLE_GAP_ADV_ITVL_MS(700),
    };
    if (ble_gap_adv_set_fields(&fields) || ble_gap_adv_rsp_set_fields(&response) ||
        ble_gap_adv_start(own_addr_type, NULL, BLE_HS_FOREVER, &params, on_gap, NULL)) {
        ESP_LOGW(TAG, "advertising did not start");
    }
}

static void on_sync(void) {
    if (ble_hs_util_ensure_addr(0) == 0 && ble_hs_id_infer_auto(1, &own_addr_type) == 0) advertise();
}

static void host_task(void *param) {
    nimble_port_run();
    nimble_port_freertos_deinit();
}

bool link_ble_start(const link_ble_callbacks_t *callbacks) {
    cb = *callbacks;
    if (nimble_port_init() != ESP_OK) return false;
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_DISP_ONLY;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    ble_att_set_preferred_mtu(LINK_FRAME_MAX + 7);
    if (ble_gatts_count_cfg(services) || ble_gatts_add_svcs(services) || ble_svc_gap_device_name_set(NAME)) return false;
    ble_store_config_init();
    nimble_port_freertos_init(host_task);
    return true;
}
