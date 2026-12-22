/* SPDX-License-Identifier: MIT */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct k_sem;

/* Single-owner ESB radio. The caller owns IRQ notification and link policy. */
struct nrf24_config {
    uint8_t address[5];
    uint8_t channel;
    uint8_t setup_retr;
    int8_t power_dbm;
    bool bitrate_2m;
    bool receive;
};

struct nrf24_tx {
    unsigned (*before_ce)(void); /* microseconds until CE, after FIFO load */
    bool no_ack;
    struct k_sem *irq;
    int64_t launch_ticks; /* zero for immediate launch */
    uint8_t setup_retr;
    uint32_t timeout_ms;
    uint32_t single_attempt_us; /* nonzero selects a tick-resolution deadline */
};

int nrf24_configure(const struct nrf24_config *config);
int nrf24_transmit(const uint8_t *payload, size_t len, const struct nrf24_tx *tx, bool *retryable);
int nrf24_receive(uint8_t *out, size_t len);
#if CONFIG_LAB_RF24_EAP4_INPUT
int nrf24_receive_pipe(uint8_t out[32], uint8_t *pipe);
#if !CONFIG_LAB_RF24_NRF24_PRX
bool nrf24_tx_received_ack_payload(void);
#endif
#endif
#if CONFIG_LAB_RF24_RX_POLL_1MS
uint32_t nrf24_rx_full_checks(void);
#endif
int nrf24_read(uint8_t reg, uint8_t *data, size_t len);
int nrf24_write(uint8_t reg, const uint8_t *data, size_t len);
int nrf24_command(uint8_t cmd);
