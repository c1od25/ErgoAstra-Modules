/* SPDX-License-Identifier: MIT */
#include <zephyr/kernel.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/hci.h>
#include <zephyr/logging/log.h>
#include <zmk_feature_split_aux/aux_control.h>
LOG_MODULE_REGISTER(split_aux, CONFIG_LOG_DEFAULT_LEVEL);

__weak bool zmk_split_bt_aux_keep_link(void) { return false; }
__weak void zmk_split_bt_aux_link_ready(struct bt_conn *conn, uint32_t generation) {
    ARG_UNUSED(conn);
    ARG_UNUSED(generation);
}
__weak void zmk_split_bt_aux_link_disconnected(struct bt_conn *conn) { ARG_UNUSED(conn); }

bool zmk_split_bt_extension_keep_central_link(void) {
    return zmk_split_bt_aux_background_central_enabled() ||
           (zmk_split_bt_aux_central_enabled() && zmk_split_bt_aux_keep_link());
}
bool zmk_split_bt_extension_keep_peripheral_link(void) {
    return zmk_split_bt_aux_background_peripheral_enabled() ||
           (zmk_split_bt_aux_peripheral_enabled() && zmk_split_bt_aux_keep_link());
}
bool zmk_split_bt_extension_requires_security(void) { return zmk_split_bt_aux_central_enabled(); }
bool zmk_split_bt_extension_open_advertising(void) { return zmk_split_bt_aux_peripheral_enabled(); }
__weak void zmk_split_bt_aux_received(enum zmk_split_bt_aux_command command) { ARG_UNUSED(command); }

__weak int zmk_split_bt_aux_status_get(struct zmk_split_bt_aux_status *status) {
    ARG_UNUSED(status);
    return -ENOTSUP;
}

__weak void zmk_split_bt_aux_status_received(const struct zmk_split_bt_aux_status *status) {
    ARG_UNUSED(status);
}

static ssize_t split_svc_aux_status(struct bt_conn *conn, const struct bt_gatt_attr *attr,
                                  void *buf, uint16_t len, uint16_t offset) {
    struct bt_conn_info info;
    if (!zmk_split_bt_aux_central_enabled() || bt_conn_get_info(conn, &info) ||
        info.role != BT_CONN_ROLE_CENTRAL) {
        return BT_GATT_ERR(BT_ATT_ERR_READ_NOT_PERMITTED);
    }
    struct zmk_split_bt_aux_status status;
    if (zmk_split_bt_aux_status_get(&status) || !zmk_split_bt_aux_status_valid(&status)) {
        return BT_GATT_ERR(BT_ATT_ERR_UNLIKELY);
    }
    uint8_t data[ZMK_SPLIT_BT_AUX_STATUS_LEN];
    zmk_split_bt_aux_status_encode(&status, data);
    return bt_gatt_attr_read(conn, attr, buf, len, offset, data, sizeof(data));
}

static void split_svc_aux_ccc(const struct bt_gatt_attr *attr, uint16_t value) {
    ARG_UNUSED(attr);
    ARG_UNUSED(value);
}

BT_GATT_SERVICE_DEFINE(aux_svc,
    BT_GATT_PRIMARY_SERVICE(BT_UUID_DECLARE_128(ZMK_SPLIT_BT_AUX_SERVICE_UUID)),
    BT_GATT_CHARACTERISTIC(BT_UUID_DECLARE_128(ZMK_SPLIT_BT_AUX_CONTROL_UUID),
                           BT_GATT_CHRC_INDICATE, BT_GATT_PERM_NONE, NULL, NULL, NULL),
    BT_GATT_CCC(split_svc_aux_ccc, BT_GATT_PERM_READ_ENCRYPT | BT_GATT_PERM_WRITE_ENCRYPT),
    BT_GATT_CHARACTERISTIC(BT_UUID_DECLARE_128(ZMK_SPLIT_BT_AUX_STATUS_UUID),
                           BT_GATT_CHRC_READ, BT_GATT_PERM_READ_ENCRYPT,
                           split_svc_aux_status, NULL, NULL),
);

bool zmk_split_bt_aux_is_connected(void) {
    if (!zmk_split_bt_aux_peripheral_available()) {
        return false;
    }
    struct bt_conn *conn = NULL;
    conn = zmk_split_bt_peripheral_conn_ref();
    if (!conn) {
        return false;
    }
    const struct bt_gatt_attr *attr = bt_gatt_find_by_uuid(
        aux_svc.attrs, aux_svc.attr_count, BT_UUID_DECLARE_128(ZMK_SPLIT_BT_AUX_CONTROL_UUID));
    bool connected = attr && bt_conn_get_security(conn) >= BT_SECURITY_L2 &&
                     bt_gatt_is_subscribed(conn, attr, BT_GATT_CCC_INDICATE);
    bt_conn_unref(conn);
    return connected;
}

/* One indication owns stable storage until Zephyr destroys its parameters.
 * No commands are saved for a future connection or automatically retried. */
static atomic_t aux_busy;
static uint8_t aux_command;
static struct bt_gatt_indicate_params aux_indication;
static struct bt_conn *aux_conn;

static void aux_indication_destroy(struct bt_gatt_indicate_params *params) {
    ARG_UNUSED(params);
    atomic_clear(&aux_busy);
}

static void aux_send_work_cb(struct k_work *work) {
    ARG_UNUSED(work);
    struct bt_conn *conn = aux_conn;
    /* The pinned connection belongs to this command. Never migrate a queued
     * clear to a new link. Indication allocation may wait, so use the dedicated
     * service queue rather than block the mode/button system workqueue. */
    int err = zmk_split_bt_aux_peripheral_available()
                  ? bt_gatt_indicate(conn, &aux_indication)
                  : -ENOTCONN;
    bt_conn_unref(conn);
    if (err) {
        LOG_WRN("Auxiliary indication failed (%d)", err);
        atomic_clear(&aux_busy);
    }
}

static K_WORK_DEFINE(aux_send_work, aux_send_work_cb);

int zmk_split_bt_aux_send(enum zmk_split_bt_aux_command command) {
    if (!zmk_split_bt_aux_peripheral_enabled() ||
        (command != ZMK_SPLIT_BT_AUX_NEXT_PROFILE && command != ZMK_SPLIT_BT_AUX_CLEAR_PROFILES)) {
        return -EINVAL;
    }
    if (!zmk_split_bt_aux_peripheral_available()) {
        return -ENOTCONN;
    }
    if (!atomic_cas(&aux_busy, 0, 1)) {
        return -EBUSY;
    }
    struct bt_conn *conn = NULL;
    conn = zmk_split_bt_peripheral_conn_ref();
    int err = -ENOTCONN;
    const struct bt_gatt_attr *attr = bt_gatt_find_by_uuid(aux_svc.attrs, aux_svc.attr_count,
                                    BT_UUID_DECLARE_128(ZMK_SPLIT_BT_AUX_CONTROL_UUID));
    if (conn && attr && bt_conn_get_security(conn) >= BT_SECURITY_L2 &&
        bt_gatt_is_subscribed(conn, attr, BT_GATT_CCC_INDICATE)) {
        aux_command = command;
        aux_indication = (struct bt_gatt_indicate_params){
            .attr = attr, .data = &aux_command, .len = sizeof(aux_command),
            .destroy = aux_indication_destroy,
        };
        aux_conn = bt_conn_ref(conn);
        err = zmk_split_bt_queue_service_work(&aux_send_work);
        if (err < 0) {
            bt_conn_unref(aux_conn);
        } else {
            err = 0;
        }
    }
    if (conn) {
        bt_conn_unref(conn);
    }
    if (err) {
        atomic_clear(&aux_busy);
    }
    return err;
}

static atomic_t aux_status_busy;
static struct bt_conn *aux_status_conn;
static struct bt_gatt_read_params aux_status_read_params;
static const struct bt_uuid_128 aux_status_uuid = BT_UUID_INIT_128(ZMK_SPLIT_BT_AUX_STATUS_UUID);

static void aux_status_read_release(void) {
    struct bt_conn *conn = aux_status_conn;
    aux_status_conn = NULL;
    bt_conn_unref(conn);
    atomic_clear(&aux_status_busy);
}

static uint8_t aux_status_read_cb(struct bt_conn *conn, uint8_t err,
                                 struct bt_gatt_read_params *params,
                                 const void *data, uint16_t length) {
    ARG_UNUSED(params);
    struct bt_conn_info info;
    struct zmk_split_bt_aux_status status;
    if (!err && conn == aux_status_conn && !bt_conn_get_info(conn, &info) &&
        info.state == BT_CONN_STATE_CONNECTED && info.role == BT_CONN_ROLE_PERIPHERAL &&
        bt_conn_get_security(conn) >= BT_SECURITY_L2 &&
        zmk_split_bt_aux_status_decode(data, length, &status)) {
        zmk_split_bt_aux_status_received(&status);
    }
    aux_status_read_release();
    return BT_GATT_ITER_STOP;
}

static void aux_status_read_work_cb(struct k_work *work) {
    ARG_UNUSED(work);
    /* A dedicated service queue may wait for an ATT buffer. The reference
     * stays pinned to this connection until the read callback or error. */
    aux_status_read_params = (struct bt_gatt_read_params){
        .func = aux_status_read_cb, .handle_count = 0,
        .by_uuid = {.start_handle = 1, .end_handle = 0xffff, .uuid = &aux_status_uuid.uuid},
    };
    if (bt_gatt_read(aux_status_conn, &aux_status_read_params)) {
        aux_status_read_release();
    }
}

static K_WORK_DEFINE(aux_status_read_work, aux_status_read_work_cb);

int zmk_split_bt_aux_refresh_status(void) {
    if (!zmk_split_bt_aux_peripheral_enabled()) {
        return -ENOTSUP;
    }
    if (!atomic_cas(&aux_status_busy, 0, 1)) {
        return -EBUSY;
    }
    struct bt_conn *conn = NULL;
    conn = zmk_split_bt_peripheral_conn_ref();
    if (!conn || bt_conn_get_security(conn) < BT_SECURITY_L2) {
        if (conn) {
            bt_conn_unref(conn);
        }
        atomic_clear(&aux_status_busy);
        return -ENOTCONN;
    }
    aux_status_conn = conn;
    int err = zmk_split_bt_queue_service_work(&aux_status_read_work);
    if (err < 0) {
        aux_status_read_release();
        return err;
    }
    return 0;
}

/* The core owns the split connection; this module owns its GATT client state.
 * Lifecycle/discovery callbacks are serialized by the Bluetooth RX thread.
 * Parameters stay alive until ATT teardown; no second radio connection. */
static struct {
    struct bt_conn *conn;
    uint32_t generation;
    struct bt_gatt_discover_params discover, ccc_discover;
    struct bt_gatt_subscribe_params subscription;
} aux_client;
static const struct bt_uuid_128 aux_service_uuid = BT_UUID_INIT_128(ZMK_SPLIT_BT_AUX_SERVICE_UUID);

static void aux_dispatch(uint8_t command) { zmk_split_bt_aux_received(command); }

static uint8_t split_central_aux_notify(struct bt_conn *conn,
                                       struct bt_gatt_subscribe_params *params,
                                       const void *data, uint16_t length) {
    if (!data) {
        params->value_handle = 0;
        return BT_GATT_ITER_STOP;
    }
    if (zmk_split_bt_aux_central_enabled() && conn == aux_client.conn &&
        bt_conn_get_security(conn) >= BT_SECURITY_L2 && length == 1 &&
        (*(const uint8_t *)data == ZMK_SPLIT_BT_AUX_NEXT_PROFILE ||
         *(const uint8_t *)data == ZMK_SPLIT_BT_AUX_CLEAR_PROFILES)) {
        int err = zmk_split_bt_central_queue_task(conn, aux_client.generation,
                                                 aux_dispatch, *(const uint8_t *)data);
        if (err) { LOG_WRN("Auxiliary command rejected (%d)", err); }
    }
    return BT_GATT_ITER_CONTINUE;
}

static uint8_t aux_discovery_cb(struct bt_conn *conn, const struct bt_gatt_attr *attr,
                               struct bt_gatt_discover_params *params) {
    if (!attr || conn != aux_client.conn ||
        !zmk_split_bt_central_link_is_valid(conn, aux_client.generation)) {
        return BT_GATT_ITER_STOP;
    }
    if (params->type == BT_GATT_DISCOVER_PRIMARY) {
        const struct bt_gatt_service_val *service = attr->user_data;
        params->uuid = NULL;
        params->type = BT_GATT_DISCOVER_CHARACTERISTIC;
        params->start_handle = attr->handle + 1;
        params->end_handle = service->end_handle;
        int err = bt_gatt_discover(conn, params);
        if (err) { LOG_WRN("AUX characteristic discovery failed (%d)", err); }
        return BT_GATT_ITER_STOP;
    }
    const struct bt_gatt_chrc *chrc = attr->user_data;
    if (bt_uuid_cmp(chrc->uuid, BT_UUID_DECLARE_128(ZMK_SPLIT_BT_AUX_CONTROL_UUID))) {
        return BT_GATT_ITER_CONTINUE;
    }
    struct bt_gatt_subscribe_params *sub = &aux_client.subscription;
    sub->disc_params = &aux_client.ccc_discover;
    sub->end_handle = params->end_handle;
    sub->value_handle = bt_gatt_attr_value_handle(attr);
    sub->notify = split_central_aux_notify;
    sub->value = BT_GATT_CCC_INDICATE;
    atomic_set_bit(sub->flags, BT_GATT_SUBSCRIBE_FLAG_NO_RESUB);
    atomic_set_bit(sub->flags, BT_GATT_SUBSCRIBE_FLAG_VOLATILE);
    int err = bt_gatt_subscribe(conn, sub);
    if (err && err != -EALREADY) { LOG_WRN("AUX subscription failed (%d)", err); }
    return BT_GATT_ITER_STOP;
}

void zmk_split_bt_extension_central_ready(struct bt_conn *conn, uint32_t generation) {
    if (!zmk_split_bt_aux_central_enabled() || aux_client.conn ||
        !zmk_split_bt_central_link_is_valid(conn, generation) ||
        bt_conn_get_security(conn) < BT_SECURITY_L2) {
        return;
    }
    aux_client.conn = bt_conn_ref(conn);
    aux_client.generation = generation;
    zmk_split_bt_aux_link_ready(conn, generation);
    aux_client.discover = (struct bt_gatt_discover_params){
        .uuid = &aux_service_uuid.uuid, .func = aux_discovery_cb,
        .start_handle = 1, .end_handle = 0xffff, .type = BT_GATT_DISCOVER_PRIMARY,
    };
    int err = bt_gatt_discover(conn, &aux_client.discover);
    if (err) { LOG_WRN("AUX service discovery failed (%d)", err); }
}

void zmk_split_bt_extension_central_disconnected(struct bt_conn *conn) {
    if (aux_client.conn != conn) { return; }
    zmk_split_bt_aux_link_disconnected(conn);
    /* The core calls this only after ATT/volatile subscription teardown. */
    bt_conn_unref(aux_client.conn);
    memset(&aux_client, 0, sizeof(aux_client));
}
