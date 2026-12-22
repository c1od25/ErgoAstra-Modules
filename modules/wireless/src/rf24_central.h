/*
 * Copyright (c) 2026 Lab RF24 demo
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

bool lab_rf24_central_source_seen(uint8_t source_id);
int8_t lab_rf24_central_source_rssi(uint8_t source_id);
/* True only when every source is present AND in shallow sleep (heartbeat
 * RF24_HB_IDLE). Drives the dongle screen's red/cyan accent. */
bool lab_rf24_central_all_idle(void);

struct lab_rf24_last_key {
    bool valid;
    uint8_t source_id;
    uint8_t position;
    bool pressed;
};

struct lab_rf24_last_key lab_rf24_central_last_key(void);
