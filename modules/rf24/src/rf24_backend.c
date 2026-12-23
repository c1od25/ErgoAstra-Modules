/* SPDX-License-Identifier: MIT */
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include "nrf24l01_driver.h"
#include <rf24_radio.h>

#define CENTRAL IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
#define INPUTS (BIT(WIRELESS_INPUT(0)) | BIT(WIRELESS_INPUT(1)))

static bool ready;
static const struct nrf24_esb_config profile = {
    .kbps = IS_ENABLED(CONFIG_LAB_RF24_BITRATE_2M) ? 2000 : 1000,
    .dbm = CONFIG_LAB_RF24_TX_POWER_DBM,
    .channel = CONFIG_LAB_RF24_CHANNEL,
    .retry_us = CONFIG_LAB_RF24_AUTO_RETR_DELAY_US,
    .retries = CONFIG_LAB_RF24_AUTO_RETR_COUNT,
    .address_bytes = 5, .crc_bytes = 2, .auto_ack = 0x1f, .ack_payload = true,
    /* Use the management, reply and input prefixes of the MIT ESB profile. */
    .address = {{0xa7, 0x40, 0x28, 0x35, 0xea}, {0x73, 0x68, 0x42, 0x35, 0xea}},
    .suffix = {0x8b, 0x4d, 0xb2},
};

void wireless_radio_stop(void) {
    nrf24_esb_close();
    ready = false;
}

static int restore(int result) {
    int rc = nrf24_esb_listen(CENTRAL ? BIT(WIRELESS_MANAGEMENT) | INPUTS : 0);
    if (rc) {
        wireless_radio_stop();
        return rc;
    }
    return result;
}

int lab_nrf24_init(void) {
    if (ready) {
        return 0;
    }
    int rc = nrf24_esb_open(&profile);
    if (rc) {
        return rc;
    }
    ready = true;
    return restore(0);
}

void lab_nrf24_wait_rx(void) { nrf24_esb_wait(k_uptime_get() + 10); }
void lab_nrf24_sync_wake_radio(void) { nrf24_esb_wake(); }

int wireless_radio_send(const struct wireless_frame *frame) {
    int rc = lab_nrf24_init();
    return rc ? rc : nrf24_esb_send(frame->pipe, frame->data, frame->len, false);
}

int wireless_radio_ack(const struct wireless_frame *frame) {
    return nrf24_esb_ack(frame->pipe, frame->data, frame->len);
}

int wireless_radio_receive(struct wireless_frame *frame) {
    if (!ready) {
        int rc = lab_nrf24_init();
        if (rc) {
            return rc;
        }
    }
    int n = nrf24_esb_read(&frame->pipe, frame->data);
    if (n < 0) {
        return n;
    }
    frame->len = n;
    return 0;
}

int lab_nrf24_sync_listen(uint8_t half, uint8_t *payload, size_t len, bool interruptible) {
    if (half > 1 || !payload || !len || len > 32) {
        return -EINVAL;
    }
    uint8_t pipe = half + 1;
    int rc = nrf24_esb_listen(BIT(pipe));
    int64_t end = k_uptime_get() + 15;
    while (!rc) {
        struct wireless_frame frame;
        rc = wireless_radio_receive(&frame);
        if (!rc) {
            k_busy_wait(300); /* Finish the automatic ACK before returning to PTX. */
            if (frame.pipe != pipe || frame.len != len) {
                return restore(-EBADMSG);
            }
            memcpy(payload, frame.data, len);
            return restore((int)len);
        }
        if (rc != -ENOENT || k_uptime_get() >= end) {
            break;
        }
        if (!CENTRAL && interruptible && wireless_keys_pending()) {
            return restore(-EINTR);
        }
        nrf24_esb_wait(end);
        rc = 0;
    }
    return restore(rc);
}

int lab_nrf24_sync_reply(uint8_t half, const uint8_t *payload, size_t len) {
    if (half > 1 || !payload || !len || len > 32) {
        return -EINVAL;
    }
    k_sleep(K_MSEC(2));
    int rc = nrf24_esb_listen(0);
    if (!rc) {
        rc = nrf24_esb_send(half + 1, payload, len, false);
    }
    return restore(rc);
}
