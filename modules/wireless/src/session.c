/* SPDX-License-Identifier: MIT */
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/drivers/entropy.h>
#include <mbedtls/platform_util.h>
#include <eap4_root.h>
#include "session.h"

BUILD_ASSERT(EAP4_MAX == sizeof(((struct wireless_frame *)0)->data));
BUILD_ASSERT(WIRELESS_IDLE_WINDOW_MS < 2U * CONFIG_LAB_RF24_SEEN_WINDOW_MS);

int lab_nrf24_send(const uint8_t *payload, size_t len) {
    struct wireless_frame tx = {.pipe = WIRELESS_MANAGEMENT};
    if (!len || len > sizeof(tx.data)) {
        return -EMSGSIZE;
    }
    tx.len = len;
    memcpy(tx.data, payload, len);
    return wireless_radio_send(&tx);
}

static int entropy(uint8_t out[16]) {
    const struct device *dev = DEVICE_DT_GET(DT_CHOSEN(zephyr_entropy));
    return device_is_ready(dev) ? entropy_get_entropy(dev, out, 16) : -ENODEV;
}

static int ensure_session(struct eap4_keyboard *k, uint8_t side, uint32_t now) {
    if (!eap4_keyboard_due(k, now)) {
        return 0;
    }
    eap4_keyboard_stop(k);
    uint8_t root[16];
    int rc = -EINVAL;
    if (hex2bin(EAP4_ROOT_HEX, 32, root, sizeof(root)) == sizeof(root)) {
        enum eap4_product product = IS_ENABLED(CONFIG_LAB_RF24_NATIVE_ESB) ? EAP4_EAAIR : EAP4_EA3;
        rc = eap4_keyboard_start(k, product, side, IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL),
                                 root, entropy, now, CONFIG_LAB_RF24_SEEN_WINDOW_MS * 2);
    }
    mbedtls_platform_zeroize(root, sizeof(root));
    return rc;
}

#if CONFIG_ZMK_SPLIT_ROLE_CENTRAL
static struct eap4_keyboard receivers[2];
static struct wireless_frame feedback[ARRAY_SIZE(receivers)];

/* Both radios lose their PRX FIFO when sending a management reply. Restore
 * the pending frame for EACH pipe, without minting a new sequence number
 * or extending either lease. Only the receiver thread touches this cache. */
void wireless_restore_feedback(void) {
    uint32_t now = k_uptime_get_32();
    for (size_t i = 0; i < ARRAY_SIZE(receivers); ++i) {
        if (feedback[i].len && !eap4_keyboard_due(&receivers[i], now)) {
            (void)wireless_radio_ack(&feedback[i]);
        }
    }
}

int wireless_receive_keys(const struct wireless_frame *frame, struct wireless_update *update) {
    uint8_t side = frame->pipe - WIRELESS_INPUT(0);
    if (side >= ARRAY_SIZE(receivers) || frame->len != EAP4_MAX) {
        return -EBADMSG;
    }
    struct eap4_keyboard *k = &receivers[side];
    uint32_t now = k_uptime_get_32();
    feedback[side].len = 0; /* This uplink consumed the preloaded ACK. */
    int rc = ensure_session(k, side, now);
    if (rc) {
        return rc;
    }
    update->before = k->keys.held;
    rc = eap4_keyboard_rx(k, now, frame->data, frame->len, &update->plan);
    if (rc) {
        return rc;
    }
    /* A full ACK FIFO must never discard a valid input or flush the other side. */
    struct wireless_frame ack = {.pipe = frame->pipe};
    int n = eap4_keyboard_tx(k, now, ack.data);
    if (n > 0) {
        ack.len = n;
        feedback[side] = ack;
        (void)wireless_radio_ack(&ack);
    }
    if (k->session.phase != EAP4_ESTABLISHED) {
        return -EAGAIN;
    }
    update->side = side;
    update->held = k->keys.held;
    update->idle = k->idle;
    return 0;
}
#else
static struct eap4_keyboard sender;

bool wireless_connecting(void) { return sender.session.phase != EAP4_ESTABLISHED; }

bool wireless_feedback_due(uint32_t now) {
    return !wireless_connecting() && now - sender.last_rx >= sender.timeout / 2;
}

void wireless_disconnect(void) {
    eap4_keyboard_stop(&sender);
    sender.keys = (struct eap4_input){0};
}

int wireless_send_keys(uint64_t held, bool idle) {
    const uint8_t side = CONFIG_LAB_RF24_PERIPHERAL_ID;
    uint32_t now = k_uptime_get_32();
    int rc = ensure_session(&sender, side, now);
    if (!rc) {
        rc = eap4_keyboard_bitmap(&sender, held, now);
    }
    if (rc) {
        return rc;
    }
    sender.idle = idle;
    struct wireless_frame tx = {.pipe = WIRELESS_INPUT(side)};
    int n = eap4_keyboard_tx(&sender, now, tx.data);
    if (n <= 0) {
        return n;
    }
    tx.len = n;
    rc = wireless_radio_send(&tx);
    struct wireless_frame ack;
    while (!wireless_radio_receive(&ack)) {
        if (ack.pipe == tx.pipe) {
            struct eap4_recovery ignored;
            eap4_keyboard_rx(&sender, k_uptime_get_32(), ack.data, ack.len, &ignored);
        }
    }
    return rc;
}
#endif
