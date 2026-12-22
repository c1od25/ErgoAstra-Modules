/* SPDX-License-Identifier: MIT */

#include <errno.h>
#include <string.h>
#include <esb.h>
#include <zephyr/kernel.h>

#include <rf24_radio.h>
#include "rf24_native_esb.h"

#define IS_RECEIVER IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
#define LINK_PIPE 0
#define REPLY_PIPE(half) (1 + (half))
#define RECEIVER_PIPES (BIT(LINK_PIPE) | BIT(WIRELESS_INPUT(0)) | BIT(WIRELESS_INPUT(1)))

BUILD_ASSERT(CONFIG_ESB_MAX_PAYLOAD_LENGTH >= 32 && CONFIG_ESB_PIPE_COUNT >= 5);

K_SEM_DEFINE(tx_done, 0, 1);
K_SEM_DEFINE(rx_ready, 0, 1);

static bool initialized;
static enum esb_mode active_mode;
static int tx_result;

static void on_esb_event(const struct esb_evt *event) {
    if (event->evt_id == ESB_EVENT_RX_RECEIVED) {
        k_sem_give(&rx_ready);
        return;
    }
    tx_result = event->evt_id == ESB_EVENT_TX_SUCCESS ? 0 : -ENOMSG;
    k_sem_give(&tx_done);
}

void rf24_native_esb_deactivate(void) {
    if (!initialized) {
        return;
    }
    if (active_mode == ESB_MODE_PRX) {
        esb_stop_rx();
        /* MPSL releases the slot asynchronously. */
        for (int i = 0; i < 15 && !esb_is_idle(); ++i) {
            k_sleep(K_MSEC(1));
        }
    }
    esb_disable();
    initialized = false;
}

static int configure(enum esb_mode mode, uint8_t rx_pipes) {
    rf24_native_esb_deactivate();
    static const uint8_t base0[] = {0xea, 0x35, 0x28, 0x40};
    static const uint8_t base1[] = {0xea, 0x35, 0x42, 0x68};
    static const uint8_t prefixes[] = {0xa7, 0x73, 0x8b, 0x4d, 0xb2};
    struct esb_config config = ESB_DEFAULT_CONFIG;
    config.mode = mode;
    config.bitrate = CONFIG_LAB_RF24_BITRATE_2M ? ESB_BITRATE_2MBPS : ESB_BITRATE_1MBPS;
    config.tx_output_power = CONFIG_LAB_RF24_TX_POWER_DBM;
    config.retransmit_delay = CONFIG_LAB_RF24_AUTO_RETR_DELAY_US;
    config.retransmit_count = CONFIG_LAB_RF24_AUTO_RETR_COUNT;
    config.tx_mode = ESB_TXMODE_MANUAL;
    config.event_handler = on_esb_event;
    config.use_fast_ramp_up = true;
    config.selective_auto_ack = true;

    k_sem_reset(&rx_ready);
    k_sem_reset(&tx_done);
    int err = esb_init(&config);
    if (err) {
        return err;
    }
    initialized = true;
    active_mode = mode;
    if ((err = esb_set_base_address_0(base0)) || (err = esb_set_base_address_1(base1)) ||
        (err = esb_set_prefixes(prefixes, ARRAY_SIZE(prefixes))) ||
        (err = esb_set_rf_channel(CONFIG_LAB_RF24_CHANNEL)) ||
        (mode == ESB_MODE_PRX &&
         ((err = esb_enable_pipes(rx_pipes)) || (err = esb_start_rx())))) {
        rf24_native_esb_deactivate();
    }
    return err;
}

int lab_nrf24_init(void) {
    if (initialized) {
        return 0;
    }
    return IS_RECEIVER ? configure(ESB_MODE_PRX, RECEIVER_PIPES) : configure(ESB_MODE_PTX, 0);
}

static int send_on_pipe(uint8_t pipe, const uint8_t *data, size_t len) {
    struct esb_payload payload = {.pipe = pipe, .length = len};
    if (!initialized) {
        int err = lab_nrf24_init();
        if (err) {
            return err;
        }
    }
    if (len > sizeof(payload.data)) {
        return -EMSGSIZE;
    }
    memcpy(payload.data, data, len);
    k_sem_reset(&tx_done);
    int err = esb_write_payload(&payload);
    if (!err) {
        err = esb_start_tx();
    }
    if (err) {
        esb_flush_tx();
        return err;
    }
    if (k_sem_take(&tx_done, K_MSEC(12))) {
        rf24_native_esb_deactivate();
        return -ETIMEDOUT;
    }
    if (tx_result) {
        esb_flush_tx();
    }
    return tx_result;
}

void wireless_radio_stop(void) { rf24_native_esb_deactivate(); }

int wireless_radio_send(const struct wireless_frame *frame) {
    if (!frame->len || frame->len > sizeof(frame->data)) {
        return -EMSGSIZE;
    }
    return send_on_pipe(frame->pipe, frame->data, frame->len);
}

int wireless_radio_ack(const struct wireless_frame *frame) {
    if (!initialized || active_mode != ESB_MODE_PRX) {
        return -ENODEV;
    }
    if (!frame->len || frame->len > sizeof(frame->data)) {
        return -EMSGSIZE;
    }
    struct esb_payload ack = {.pipe = frame->pipe, .length = frame->len};
    memcpy(ack.data, frame->data, frame->len);
    return esb_write_payload(&ack);
}

int wireless_radio_receive(struct wireless_frame *frame) {
    if (IS_RECEIVER && !initialized) {
        int err = lab_nrf24_init();
        if (err) {
            return err;
        }
    }
    struct esb_payload packet;
    if (!initialized || esb_read_rx_payload(&packet)) {
        return -ENOENT;
    }
    if (!packet.length || packet.length > sizeof(frame->data)) {
        return -EMSGSIZE;
    }
    frame->len = packet.length;
    frame->pipe = packet.pipe;
    memcpy(frame->data, packet.data, packet.length);
    return 0;
}

void lab_nrf24_wait_rx(void) { k_sem_take(&rx_ready, K_MSEC(10)); }
void lab_nrf24_sync_wake_radio(void) { k_sem_give(&rx_ready); }

int lab_nrf24_sync_listen(uint8_t half, uint8_t *payload, size_t len, bool interruptible) {
    int err = configure(ESB_MODE_PRX, BIT(REPLY_PIPE(half)));
    if (!err) {
        int64_t deadline = k_uptime_get() + 15;
        do {
            struct wireless_frame frame;
            err = wireless_radio_receive(&frame);
            if (!err) {
                if (frame.pipe != REPLY_PIPE(half) || frame.len != len) {
                    err = -EBADMSG;
                } else {
                    memcpy(payload, frame.data, len);
                    err = len;
                }
            }
            if (err != -ENOENT) {
                if (err > 0) {
                    k_busy_wait(300); /* Let ESB finish transmitting the hardware ACK. */
                }
                break;
            }
            if (!IS_RECEIVER && interruptible && wireless_keys_pending()) {
                err = -EINTR;
                break;
            }
            k_sem_take(&rx_ready, K_TIMEOUT_ABS_MS(deadline));
        } while (k_uptime_get() < deadline);
    }
    int restore = configure(ESB_MODE_PTX, 0);
    return restore ? restore : err;
}

int lab_nrf24_sync_reply(uint8_t half, const uint8_t *payload, size_t len) {
    k_sleep(K_MSEC(2));
    int err = configure(ESB_MODE_PTX, 0);
    if (!err) {
        err = send_on_pipe(REPLY_PIPE(half), payload, len);
    }
    int restore = configure(ESB_MODE_PRX, RECEIVER_PIPES);
    return restore ? restore : err;
}
