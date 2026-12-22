/*
 * Copyright (c) 2026 Lab RF24 demo
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

int lab_nrf24_init(void);
int lab_nrf24_set_power(bool on);
int lab_nrf24_recover_rx(void);
int lab_nrf24_send(const uint8_t *payload, size_t len);
int lab_nrf24_send_key(const uint8_t *payload, size_t len);
int lab_nrf24_listen_window(void);
int lab_nrf24_poll_rx(uint8_t *out, size_t len);
uint32_t lab_nrf24_rx_full_checks(void);
uint8_t lab_nrf24_channel(void);
void lab_nrf24_note_input_channel(uint8_t channel, int64_t rx_ticks, bool idle);
int64_t lab_nrf24_hop_rx_step(void);
bool lab_nrf24_hop_synced(void);
void lab_nrf24_hop_sync(int64_t local_ticks, uint32_t peer_phase_us, uint32_t lifetime_ms);
int64_t lab_nrf24_reply_arrival_us(void);
/* All calls require a single thread owner (PTX uses tx_mutex). After poll_rx
 * returns -ENOENT, wait for IRQ or a bounded 10 ms FIFO fallback, then drain. */
void lab_nrf24_wait_rx(void);
/* Same radio ownership as wait_rx(); false when the absolute deadline expires. */
bool lab_nrf24_wait_rx_until(int64_t deadline_ticks);
/* Read OBSERVE_TX counters (PTX side; call from thread context, not ISR).
 * Returns 0 with arc/plos filled, negative errno when radio not ready. */
int lab_nrf24_observe(uint8_t *arc, uint8_t *plos);

/* The radio owner checks cancel after each wake and restores the main pipe
 * before returning. The producer only needs to wake the owner. */
int lab_nrf24_sync_request(uint8_t half, const uint8_t *request, uint8_t *response, size_t len,
                           bool (*cancel)(void), int64_t *read_ticks);
int lab_nrf24_sync_reply(uint8_t half, const uint8_t *payload, size_t len);
struct rf24_rx_stamp {
    int64_t ticks;
    uint8_t channel;
};
int lab_nrf24_sync_reply_to(uint8_t half, uint8_t *payload, size_t len,
                           const struct rf24_rx_stamp *request,
                           int (*prepare)(uint8_t *payload, uint8_t half));
void lab_nrf24_sync_wake_radio(void);
