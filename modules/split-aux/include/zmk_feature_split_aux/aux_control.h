/* SPDX-License-Identifier: MIT */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <zephyr/sys/util.h>
#include <zmk/split/bluetooth/extension.h>
#include <zmk/split/bluetooth/uuid.h>

enum zmk_split_bt_aux_command {
    ZMK_SPLIT_BT_AUX_NEXT_PROFILE = 1,
    ZMK_SPLIT_BT_AUX_CLEAR_PROFILES = 2,
};

/* Auxiliary controls share the split link. Ordinary key transport
 * follows the runtime split role and mode. Opt-in dual-role images use
 * the host HID half as receiver and the other half as sender. */
static inline bool zmk_split_bt_aux_central_enabled(void) {
    return IS_ENABLED(CONFIG_ZMK_SPLIT_BLE_AUX_CONTROL) && IS_ENABLED(CONFIG_ZMK_BLE_HID);
}

static inline bool zmk_split_bt_aux_peripheral_enabled(void) {
    return IS_ENABLED(CONFIG_ZMK_SPLIT_BLE_AUX_CONTROL) && !IS_ENABLED(CONFIG_ZMK_BLE_HID);
}

static inline bool zmk_split_bt_aux_background_central_enabled(void) {
    return zmk_split_bt_aux_central_enabled() &&
           IS_ENABLED(CONFIG_ZMK_SPLIT_BLE_AUX_BACKGROUND_LINK);
}

static inline bool zmk_split_bt_aux_background_peripheral_enabled(void) {
    return zmk_split_bt_aux_peripheral_enabled() &&
           IS_ENABLED(CONFIG_ZMK_SPLIT_BLE_AUX_BACKGROUND_LINK);
}


static inline bool zmk_split_bt_aux_peripheral_available(void) {
    return zmk_split_bt_aux_peripheral_enabled() &&
           (zmk_split_bt_aux_background_peripheral_enabled() || zmk_split_bt_transport_available());
}

int zmk_split_bt_aux_send(enum zmk_split_bt_aux_command command);
void zmk_split_bt_aux_received(enum zmk_split_bt_aux_command command);
/* Peripheral link is encrypted and the central subscribed to AUX commands. */
bool zmk_split_bt_aux_is_connected(void);

/* Optional authoritative LED state over the encrypted split connection.
 * Current EA2 right does not poll it. Phases let both halves show the same pattern without guessing
 * whether a remote NEXT/CLEAR command was actually executed. */
struct zmk_split_bt_aux_status {
    uint8_t profile;
    uint16_t profile_phase_ms;
    uint16_t clear_elapsed_ms; /* UINT16_MAX when no clear feedback is active. */
    uint8_t clear_sequence;
};

#define ZMK_SPLIT_BT_AUX_STATUS_LEN 7

static inline bool zmk_split_bt_aux_status_valid(const struct zmk_split_bt_aux_status *status) {
    return status->profile < 3 && status->profile_phase_ms < 3000 &&
           (status->clear_elapsed_ms < 900 || status->clear_elapsed_ms == UINT16_MAX);
}

static inline void zmk_split_bt_aux_status_encode(const struct zmk_split_bt_aux_status *status,
                                                uint8_t data[ZMK_SPLIT_BT_AUX_STATUS_LEN]) {
    data[0] = 1; /* wire version */
    data[1] = status->profile;
    data[2] = status->profile_phase_ms;
    data[3] = status->profile_phase_ms >> 8;
    data[4] = status->clear_elapsed_ms;
    data[5] = status->clear_elapsed_ms >> 8;
    data[6] = status->clear_sequence;
}

static inline bool zmk_split_bt_aux_status_decode(const void *buffer, size_t length,
                                                struct zmk_split_bt_aux_status *status) {
    if (!buffer || length != ZMK_SPLIT_BT_AUX_STATUS_LEN) {
        return false;
    }
    const uint8_t *data = buffer;
    if (data[0] != 1) {
        return false;
    }
    *status = (struct zmk_split_bt_aux_status){
        .profile = data[1],
        .profile_phase_ms = data[2] | ((uint16_t)data[3] << 8),
        .clear_elapsed_ms = data[4] | ((uint16_t)data[5] << 8),
        .clear_sequence = data[6],
    };
    return zmk_split_bt_aux_status_valid(status);
}

int zmk_split_bt_aux_status_get(struct zmk_split_bt_aux_status *status);
void zmk_split_bt_aux_status_received(const struct zmk_split_bt_aux_status *status);
int zmk_split_bt_aux_refresh_status(void);

/* Optional policy and observer for another service on the same split link. */
struct bt_conn;
bool zmk_split_bt_aux_keep_link(void);
void zmk_split_bt_aux_link_ready(struct bt_conn *conn, uint32_t generation);
void zmk_split_bt_aux_link_disconnected(struct bt_conn *conn);

#define ZMK_SPLIT_BT_AUX_SERVICE_UUID ZMK_BT_SPLIT_UUID(0x00000009)
#define ZMK_SPLIT_BT_AUX_CONTROL_UUID ZMK_BT_SPLIT_UUID(0x00000007)
#define ZMK_SPLIT_BT_AUX_STATUS_UUID ZMK_BT_SPLIT_UUID(0x00000008)
