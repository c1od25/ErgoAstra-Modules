/* SPDX-License-Identifier: MIT */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Opaque authenticated envelope. Only the radio owner calls these functions. */
#define LS_AIR 32
#define LS_NATIVE_LEFT 3
#define LS_NATIVE_RIGHT 4
#define LS_EXTERNAL_PIPE 1

struct ls_packet {
    uint8_t pipe, len;
    uint8_t data[LS_AIR];
};

/* Native ESB must already be configured in DPL/manual mode. */
int ls_native_queue(uint8_t pipe, const uint8_t frame[LS_AIR]);
int ls_native_read(struct ls_packet *packet);

/* External: configure with CE low after normal radio setup, start RX afterwards.
 * PTX must already have TX_ADDR and RX_ADDR_P0 set to the layer address. */
int ls_external_enable(bool prx, const uint8_t address[5]);
int ls_external_preload(const uint8_t frame[LS_AIR]);
int ls_external_read(struct ls_packet *packet);
