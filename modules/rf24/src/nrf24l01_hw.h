/* SPDX-License-Identifier: MIT */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

int nrf24l01_hw_init(void (*irq_callback)(void));
void nrf24l01_hw_stop(void);
int nrf24l01_hw_ce(bool active);
int nrf24l01_hw_spi(const uint8_t *command, uint8_t *response, size_t length);

#if CONFIG_LAB_RF24_HW_CE
int nrf24l01_hw_init_ce(void);
void nrf24l01_hw_schedule_ce(uint32_t delay_us, uint32_t width_us);
void nrf24l01_hw_cancel_ce(void);
#endif
