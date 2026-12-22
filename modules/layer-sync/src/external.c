/* SPDX-License-Identifier: MIT */
#include <errno.h>
#include <string.h>
#include "layer_probe.h"
#include "nrf24l01_hw.h"
#include "nrf24l01_radio.h"
#include "nrf24l01_regs.h"

#define LS_FEATURE_ACK BIT(1)
#define LS_W_ACK 0xa8u
#define LS_TX_FULL BIT(0)
#define LS_RX_ADDR_P1 0x0bu

static int checked_write(uint8_t reg, const uint8_t *data, size_t len) {
    uint8_t actual[5];
    int rc = nrf24_write(reg, data, len);
    if (!rc) {
        rc = nrf24_read(reg, actual, len);
    }
    return rc ? rc : (memcmp(actual, data, len) ? -EIO : 0);
}

int ls_external_enable(bool prx, const uint8_t address[5]) {
    uint8_t mask = prx ? BIT(0) | BIT(LS_EXTERNAL_PIPE) : BIT(0);
    uint8_t features = FEATURE_EN_DPL | LS_FEATURE_ACK;
    int rc = checked_write(R_FEATURE, &features, 1);
    if (!rc && prx) {
        rc = checked_write(LS_RX_ADDR_P1, address, 5);
    }
    const uint8_t regs[] = {R_DYNPD, R_EN_AA, R_EN_RXADDR};
    for (unsigned i = 0; !rc && i < sizeof(regs); i++) {
        rc = checked_write(regs[i], &mask, 1);
    }
    return rc;
}

int ls_external_preload(const uint8_t frame[LS_AIR]) {
    uint8_t cmd[LS_AIR + 1] = {LS_W_ACK | LS_EXTERNAL_PIPE};
    uint8_t response[sizeof(cmd)];
    memcpy(cmd + 1, frame, LS_AIR);
    int rc = nrf24l01_hw_spi(cmd, response, sizeof(cmd));
    /* STATUS is sampled before this write. Never flush the shared TX FIFO. */
    return rc ? rc : ((response[0] & LS_TX_FULL) ? -ENOSPC : 0);
}

int ls_external_read(struct ls_packet *packet) {
    uint8_t fifo, width;
    int rc = nrf24_read(R_FIFO_STATUS, &fifo, 1);
    if (rc || (fifo & BIT(0))) {
        return rc ? rc : -ENOENT;
    }
    rc = nrf24_read(R_RX_PL_WID, &width, 1);
    if (rc) {
        return rc;
    }
    if (!width || width > LS_AIR) {
        rc = nrf24_command(FLUSH_RX);
        return rc ? rc : -EMSGSIZE;
    }
    uint8_t cmd[LS_AIR + 1] = {R_RX_PAYLOAD};
    uint8_t response[sizeof(cmd)];
    rc = nrf24l01_hw_spi(cmd, response, width + 1);
    if (rc) {
        return rc;
    }
    /* Associate the pipe with the actual FIFO pop, not an earlier IRQ edge. */
    packet->pipe = (response[0] >> 1) & 7;
    packet->len = width;
    memcpy(packet->data, response + 1, width);
    return 0;
}
