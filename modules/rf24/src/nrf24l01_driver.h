/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdbool.h>
#include <stdint.h>

/* One radio owner, thread context only. Addresses are in SPI order (LSB first).
 * Pipes 2..5 share pipe 1's high bytes. Width zero selects dynamic payloads. */
struct nrf24_esb_config {
    uint16_t kbps, retry_us;
    int8_t dbm;
    uint8_t channel, retries, address_bytes, crc_bytes, auto_ack;
    uint8_t address[2][5], suffix[4], width[6];
    bool ack_payload;
};

int nrf24_esb_open(const struct nrf24_esb_config *config);
void nrf24_esb_close(void);
int nrf24_esb_listen(uint8_t pipes); /* zero returns to standby TX */
int nrf24_esb_send(uint8_t pipe, const uint8_t *data, uint8_t length, bool no_ack);
int nrf24_esb_ack(uint8_t pipe, const uint8_t *data, uint8_t length);
/* Returns the byte count, -ENOENT for empty, or another negative errno. */
int nrf24_esb_read(uint8_t *pipe, uint8_t data[32]);
void nrf24_esb_wait(int64_t deadline_ms);
void nrf24_esb_wake(void);
