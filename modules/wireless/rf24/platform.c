/* SPDX-License-Identifier: GPL-2.0-only */
#include <zephyr/kernel.h>
#include <zephyr/devicetree.h>
#include <string.h>
#include "/module/src/nrf24l01_hw.h"
#include "rf24_radio.h"

static K_SEM_DEFINE(ready, 0, 1);
static int io_error;
static bool configured;
static const uint8_t base[] = DT_PROP(DT_CHOSEN(zmk_lab_rf24_radio), address);
BUILD_ASSERT(sizeof(base) == 5);

void lab_nrf24_sync_wake_radio(void) { k_sem_give(&ready); }
void lab_nrf24_wait_rx(void) { k_sem_take(&ready, K_MSEC(10)); }
void delay(unsigned ms) { k_msleep(ms); }
void delayMicroseconds(unsigned us) { k_busy_wait(us); }
uint32_t millis(void) { return k_uptime_get_32(); }

int ea_platform_start(uint8_t address[5]) {
    memcpy(address, base, sizeof(base));
    if (!configured) {
        int rc = nrf24l01_hw_init(lab_nrf24_sync_wake_radio);
        if (rc) {
            return rc;
        }
        configured = true;
    }
    return 0;
}

void digitalWrite(uint16_t pin, bool high) {
    int rc = nrf24l01_hw_ce(high);
    if (rc) {
        io_error = rc;
    }
}

void ea_spi(const uint8_t *tx, uint8_t *rx, size_t n) {
    int rc = nrf24l01_hw_spi(tx, rx, n);
    if (rc) {
        memset(rx, 0xff, n);
        io_error = rc;
    }
}

int ea_io_result(int result) {
    int rc = io_error;
    io_error = 0;
    return rc ? rc : result;
}
