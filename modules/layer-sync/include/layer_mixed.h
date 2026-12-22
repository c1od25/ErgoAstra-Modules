/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>

/* All exchanges run in the current radio owner's worker, never in the ISR. */
void ls_input_seen(uint8_t side, uint32_t now);
int ls_hub_exchange(uint8_t side, const uint8_t frame[32], uint8_t ack[32], uint32_t now);
int ls_mixed_radio_start(void);
int ls_mixed_radio_poll(const uint8_t frame[32], uint8_t ack[32]);
void ls_mixed_radio_stop(void);
