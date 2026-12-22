/* SPDX-License-Identifier: GPL-2.0-only */
#include <errno.h>
#include "rf24_radio.h"
#include <RF24.h>

extern "C" int ea_platform_start(uint8_t address[5]);
extern "C" int ea_io_result(int result);

static RF24 radio(1, 2);
static uint8_t addresses[5][5];
static bool running;
static uint8_t tx_pipe;

static void listen() {
    radio.openReadingPipe(0, addresses[0]);
    // Pipes 2..5 share the four most significant bytes of pipe 1.
    radio.openReadingPipe(1, addresses[1]);
    radio.closeReadingPipe(1);
    radio.openReadingPipe(3, addresses[3]);
    radio.openReadingPipe(4, addresses[4]);
    radio.startListening();
}

int lab_nrf24_init() {
    if (running) {
        return 0;
    }
    int rc = ea_platform_start(addresses[0]);
    if (rc) {
        return rc;
    }
    for (unsigned i = 1; i < 5; ++i) {
        memcpy(addresses[i], addresses[0], 5);
        addresses[i][0] ^= i;
    }
    if (!radio.begin() || !radio.setDataRate(RF24_2MBPS)) {
        return ea_io_result(-ENODEV);
    }
    radio.setChannel(CONFIG_LAB_RF24_CHANNEL);
    radio.setPALevel(RF24_PA_MAX);
    radio.setCRCLength(RF24_CRC_16);
    radio.setAutoAck(true);
    // RF24::begin masks all IRQ sources. Wake on RX only (including ACK
    // payloads); synchronous write() already consumes the TX status flags.
    radio.setStatusFlags(RF24_RX_DR);
    radio.setRetries(CONFIG_LAB_RF24_AUTO_RETR_DELAY_US / 250 - 1,
                     CONFIG_LAB_RF24_AUTO_RETR_COUNT);
    radio.enableAckPayload();
    radio.enableDynamicPayloads();
#if CONFIG_ZMK_SPLIT_ROLE_CENTRAL
    listen();
#else
    radio.closeReadingPipe(1);
    radio.closeReadingPipe(2);
    tx_pipe = WIRELESS_INPUT(CONFIG_LAB_RF24_PERIPHERAL_ID);
    radio.stopListening(addresses[tx_pipe]);
#endif
    rc = ea_io_result(0);
    running = rc == 0;
    return rc;
}

void wireless_radio_stop() {
    radio.powerDown();
    running = false;
}

static int transmit(uint8_t pipe, const uint8_t *data, size_t len) {
    if (!running || pipe >= 5 || !len || len > 32) {
        return -EINVAL;
    }
    if (pipe != tx_pipe) {
        radio.stopListening(addresses[pipe]);
        tx_pipe = pipe;
    }
    radio.failureDetected = false;
    bool sent = radio.write(data, len);
    return ea_io_result(radio.failureDetected ? -EIO : sent ? 0 : -ENOMSG);
}

int wireless_radio_send(const wireless_frame *frame) {
    return transmit(frame->pipe, frame->data, frame->len);
}

int wireless_radio_receive(wireless_frame *frame) {
    uint8_t pipe;
    if (!radio.available(&pipe)) {
        return ea_io_result(-ENOENT);
    }
    uint8_t len = radio.getDynamicPayloadSize();
    if (!len || len > sizeof(frame->data)) {
        radio.flush_rx();
        return ea_io_result(-EMSGSIZE);
    }
    radio.read(frame->data, len);
    frame->len = len;
#if CONFIG_ZMK_SPLIT_ROLE_CENTRAL
    frame->pipe = pipe;
#else
    // PTX receives all ACK payloads on pipe 0, regardless of the TX address.
    frame->pipe = tx_pipe;
#endif
    return ea_io_result(0);
}

int wireless_radio_ack(const wireless_frame *frame) {
    if (frame->pipe >= 5 || !frame->len || frame->len > sizeof(frame->data)) {
        return -EINVAL;
    }
    return ea_io_result(radio.writeAckPayload(frame->pipe, frame->data, frame->len) ? 0 : -ENOSPC);
}

int lab_nrf24_sync_listen(uint8_t half, uint8_t *payload, size_t len, bool interruptible) {
    if (half > 1 || len > 32) {
        return -EINVAL;
    }
    radio.openReadingPipe(0, addresses[1 + half]);
    radio.startListening();
    const uint32_t start = millis();
    wireless_frame reply;
    int rc;
    while ((rc = wireless_radio_receive(&reply)) == -ENOENT && millis() - start < 15) {
#if !CONFIG_ZMK_SPLIT_ROLE_CENTRAL
        if (interruptible && wireless_keys_pending()) {
            rc = -EINTR;
            break;
        }
#endif
        lab_nrf24_wait_rx();
    }
    if (!rc) {
        delayMicroseconds(300);
        if (reply.len == len) {
            memcpy(payload, reply.data, len);
            rc = len;
        } else {
            rc = -EMSGSIZE;
        }
    }
    radio.stopListening(addresses[tx_pipe]);
    return ea_io_result(rc);
}

int lab_nrf24_sync_reply(uint8_t half, const uint8_t *payload, size_t len) {
    if (half > 1) {
        return -EINVAL;
    }
    delay(2);
    // A management response temporarily owns the radio. Always restore PRX.
    tx_pipe = 0xff;
    int rc = transmit(1 + half, payload, len);
    listen();
    return ea_io_result(rc);
}
