/* SPDX-License-Identifier: MIT
 * Nordic nRF24L01+ Product Specification v1.0, sections 6, 7, 8 and 9.
 */
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include "nrf24l01_driver.h"
#include "nrf24l01_hw.h"
#include "nrf24l01_regs.h"

#define RX_WIDTH_0 0x11
#define WRITE_REG 0x20
#define IRQ_FLAGS (STATUS_RX_DR | STATUS_TX_DS | STATUS_MAX_RT)
#define ALL_PIPES 0x3f

static K_SEM_DEFINE(event, 0, 1);
static struct nrf24_esb_config cfg;
static bool opened;
static uint8_t listening, tx_pipe, crc;

void nrf24_esb_wake(void) { k_sem_give(&event); }
void nrf24_esb_wait(int64_t deadline_ms) {
    k_sem_take(&event, K_TIMEOUT_ABS_MS(deadline_ms));
}

static int spi(uint8_t op, const uint8_t *out, uint8_t *in, size_t n, uint8_t *status) {
    uint8_t command[33] = {op}, result[33];
    if (out) {
        memcpy(command + 1, out, n);
    }
    int rc = nrf24l01_hw_spi(command, result, n + 1);
    if (rc) {
        return rc;
    }
    if (result[0] & 0x80) {
        return -EIO;
    }
    if (status) {
        *status = result[0];
    }
    if (in) {
        memcpy(in, result + 1, n);
    }
    return 0;
}

static int put(uint8_t reg, uint8_t value) {
    return spi(WRITE_REG | reg, &value, NULL, 1, NULL);
}

static int command(uint8_t op) { return spi(op, NULL, NULL, 0, NULL); }

#define TRY(call) do { int error = (call); if (error) return error; } while (0)

static int check(uint8_t reg, uint8_t expected) {
    uint8_t value;
    TRY(spi(reg, NULL, &value, 1, NULL));
    return value == expected ? 0 : -EIO;
}

static int setup(void) {
    uint8_t rate = cfg.kbps == 250 ? BIT(5) : cfg.kbps == 2000 ? BIT(3) : 0;
    uint8_t rf = rate | (((cfg.dbm + 18) / 6) << 1) | 1;
    uint8_t dyn = 0;
    TRY(put(R_CONFIG, crc));
    TRY(put(R_SETUP_AW, cfg.address_bytes - 2));
    TRY(put(R_RF_CH, cfg.channel));
    TRY(put(R_RF_SETUP, rf));
    TRY(put(R_SETUP_RETR, ((cfg.retry_us / 250 - 1) << 4) | cfg.retries));
    TRY(put(R_EN_AA, cfg.auto_ack));
    for (int i = 0; i < 6; ++i) {
        TRY(put(RX_WIDTH_0 + i, cfg.width[i]));
        if (!cfg.width[i]) {
            dyn |= BIT(i);
        }
        if (i < 2) {
            TRY(spi(WRITE_REG | (R_RX_ADDR_P0 + i), cfg.address[i], NULL, cfg.address_bytes, NULL));
        } else {
            TRY(put(R_RX_ADDR_P0 + i, cfg.suffix[i - 2]));
        }
    }
    uint8_t features = BIT(0) | (dyn ? FEATURE_EN_DPL : 0) |
                       (cfg.ack_payload ? FEATURE_EN_ACK_PAY : 0);
    TRY(put(R_FEATURE, features));
    uint8_t actual;
    TRY(spi(R_FEATURE, NULL, &actual, 1, NULL));
    if (actual != features) {
        const uint8_t unlock = 0x73;
        TRY(spi(0x50, &unlock, NULL, 1, NULL));
        TRY(put(R_FEATURE, features));
        TRY(check(R_FEATURE, features));
    }
    TRY(put(R_DYNPD, dyn));
    TRY(check(R_DYNPD, dyn));
    TRY(check(R_RF_CH, cfg.channel));
    TRY(check(R_SETUP_AW, cfg.address_bytes - 2));
    /* RF_SETUP bit zero is obsolete; only check the data rate and PA bits. */
    TRY(spi(R_RF_SETUP, NULL, &actual, 1, NULL));
    if ((actual ^ rf) & 0x2e) {
        return -EIO;
    }
    TRY(command(FLUSH_RX));
    TRY(command(FLUSH_TX));
    TRY(put(R_STATUS, IRQ_FLAGS));
    TRY(put(R_EN_RXADDR, 1));
    TRY(put(R_CONFIG, crc | CONFIG_PWR_UP | CONFIG_MASK_RX_DR));
    k_sleep(K_MSEC(2));
    return 0;
}

void nrf24_esb_close(void) {
    if (opened) {
        nrf24l01_hw_ce(false);
        (void)put(R_CONFIG, crc);
        nrf24l01_hw_stop();
        opened = false;
    }
}

int nrf24_esb_open(const struct nrf24_esb_config *c) {
    if (opened) {
        return -EBUSY;
    }
    if (!c || c->channel > 125 || c->address_bytes < 3 || c->address_bytes > 5 ||
        c->crc_bytes > 2 || (!c->crc_bytes && c->auto_ack) || c->auto_ack > ALL_PIPES ||
        c->dbm < -18 || c->dbm > 0 || c->dbm % 6 || c->retries > 15 ||
        c->retry_us < 250 || c->retry_us > 4000 || c->retry_us % 250 ||
        (c->kbps != 250 && c->kbps != 1000 && c->kbps != 2000) ||
        (c->ack_payload && (!c->auto_ack || c->width[0]))) {
        return -EINVAL;
    }
    for (int i = 0; i < 6; ++i) {
        if (c->width[i] > 32) {
            return -EINVAL;
        }
    }
    TRY(nrf24l01_hw_init(nrf24_esb_wake));
    opened = true;
    cfg = *c;
    crc = cfg.crc_bytes ? CONFIG_EN_CRC | (cfg.crc_bytes == 2 ? CONFIG_CRCO : 0) : 0;
    listening = 0;
    tx_pipe = 0xff;
    k_sem_reset(&event);
    int rc = setup();
    if (rc) {
        nrf24_esb_close();
    }
    return rc;
}

int nrf24_esb_listen(uint8_t pipes) {
    if (!opened) {
        return -ENODEV;
    }
    if (pipes > ALL_PIPES) {
        return -EINVAL;
    }
    TRY(nrf24l01_hw_ce(false));
    listening = 0;
    tx_pipe = 0xff;
    /* The TX FIFO is shared between outbound data and preloaded acknowledgements. */
    TRY(command(FLUSH_TX));
    TRY(put(R_STATUS, IRQ_FLAGS));
    TRY(put(R_EN_RXADDR, pipes ? pipes : 1));
    if (pipes) {
        TRY(spi(WRITE_REG | R_RX_ADDR_P0, cfg.address[0], NULL, cfg.address_bytes, NULL));
    }
    uint8_t mode = pipes ? CONFIG_PRIM_RX | CONFIG_MASK_TX_DS | CONFIG_MASK_MAX_RT
                         : CONFIG_MASK_RX_DR;
    TRY(put(R_CONFIG, crc | CONFIG_PWR_UP | mode));
    if (pipes) {
        TRY(nrf24l01_hw_ce(true));
        listening = pipes;
    }
    return 0;
}

static int launch(uint8_t pipe, const uint8_t *data, uint8_t length, bool no_ack) {
    uint8_t address[5];
    memcpy(address, cfg.address[pipe != 0], cfg.address_bytes);
    if (pipe > 1) {
        address[0] = cfg.suffix[pipe - 2];
    }
    TRY(spi(WRITE_REG | R_TX_ADDR, address, NULL, cfg.address_bytes, NULL));
    TRY(spi(WRITE_REG | R_RX_ADDR_P0, address, NULL, cfg.address_bytes, NULL));
    tx_pipe = pipe;
    TRY(put(R_STATUS, IRQ_FLAGS));
    k_sem_reset(&event);
    TRY(spi(no_ack ? W_TX_PAYLOAD_NO_ACK : W_TX_PAYLOAD, data, NULL, length, NULL));
    TRY(nrf24l01_hw_ce(true));
    k_busy_wait(15);
    TRY(nrf24l01_hw_ce(false));
    /* Include radio ramp and worst case 32-byte data and ACK at the selected rate. */
    int64_t end = k_uptime_get() + 3 + (cfg.retries + 1) *
                  (cfg.retry_us + 400 + 680000 / cfg.kbps + 999) / 1000;
    for (;;) {
        nrf24_esb_wait(end);
        uint8_t status;
        TRY(spi(0xff, NULL, NULL, 0, &status));
        if (status & (STATUS_TX_DS | STATUS_MAX_RT)) {
            TRY(put(R_STATUS, STATUS_TX_DS | STATUS_MAX_RT));
            return status & STATUS_MAX_RT ? -ENOMSG : 0;
        }
        if (k_uptime_get() >= end) {
            return -ETIMEDOUT;
        }
    }
}

int nrf24_esb_send(uint8_t pipe, const uint8_t *data, uint8_t length, bool no_ack) {
    if (!opened || listening) {
        return -EACCES;
    }
    if (pipe >= 6 || !data || !length || length > 32 ||
        (cfg.width[pipe] && cfg.width[pipe] != length)) {
        return -EINVAL;
    }
    int rc = launch(pipe, data, length, no_ack);
    if (rc) {
        nrf24l01_hw_ce(false);
        (void)command(FLUSH_TX);
        (void)put(R_STATUS, IRQ_FLAGS);
    }
    return rc;
}

int nrf24_esb_ack(uint8_t pipe, const uint8_t *data, uint8_t length) {
    if (!opened || pipe >= 6 || !data || !length || length > 32 || !cfg.ack_payload ||
        !(listening & cfg.auto_ack & BIT(pipe)) || cfg.width[pipe]) {
        return -EINVAL;
    }
    uint8_t status;
    TRY(spi(W_ACK_PAYLOAD(pipe), data, NULL, length, &status));
    return status & BIT(0) ? -ENOSPC : 0;
}

int nrf24_esb_read(uint8_t *pipe, uint8_t data[32]) {
    if (!opened || !pipe || !data) {
        return -EINVAL;
    }
    /* Clear first: an arrival after the FIFO check must produce a fresh IRQ. */
    TRY(put(R_STATUS, STATUS_RX_DR));
    uint8_t fifo, status;
    TRY(spi(R_FIFO_STATUS, NULL, &fifo, 1, NULL));
    if (fifo & 1) {
        return -ENOENT;
    }
    TRY(spi(0xff, NULL, NULL, 0, &status));
    uint8_t source = (status >> 1) & 7;
    if (source >= 6) {
        return -EAGAIN;
    }
    uint8_t length = cfg.width[source];
    if (!length) {
        TRY(spi(R_RX_PL_WID, NULL, &length, 1, NULL));
        if (!length || length > 32) {
            TRY(command(FLUSH_RX));
            return -EBADMSG;
        }
    }
    TRY(spi(R_RX_PAYLOAD, NULL, data, length, NULL));
    *pipe = listening ? source : tx_pipe;
    return length;
}
