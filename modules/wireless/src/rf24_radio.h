/* SPDX-License-Identifier: MIT */
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif

/* Single radio owner per device. An ACK completes the hardware transaction,
 * not application delivery. Pipe 0: management, 1/2: replies, 3/4: input. */
#define WIRELESS_MANAGEMENT 0
#define WIRELESS_INPUT(side) (3 + (side))
struct wireless_frame {
    uint8_t pipe, len, data[32];
};
int wireless_radio_send(const struct wireless_frame *frame);
int wireless_radio_receive(struct wireless_frame *frame);
int wireless_radio_ack(const struct wireless_frame *frame);
void wireless_radio_stop(void);

/* Management requests use the same bounded data path as key frames. */
int lab_nrf24_init(void);
int lab_nrf24_send(const uint8_t *payload, size_t len);
void lab_nrf24_wait_rx(void);
void lab_nrf24_sync_wake_radio(void);
bool wireless_keys_pending(void);
int lab_nrf24_sync_listen(uint8_t half, uint8_t *payload, size_t len, bool interruptible);
int lab_nrf24_sync_reply(uint8_t half, const uint8_t *payload, size_t len);
#ifdef __cplusplus
}
#endif
