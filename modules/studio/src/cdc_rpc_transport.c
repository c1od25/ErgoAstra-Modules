/*
 * Copyright (c) 2026 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

/*
 * Studio RPC transport on a composite CDC ACM function.
 *
 * This transport uses the interrupt-driven UART API. It drains responses
 * as soon as bytes are queued and yields when the CDC FIFO is full.
 *
 * The transport reuses the shared RPC ring buffers (`zmk_rpc_get_rx_buf()` /
 * `zmk_rpc_get_tx_buf()`). The module disables the built-in USB RPC transport
 * when this implementation is selected.
 */

#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/sys/ring_buffer.h>

#include <zephyr/logging/log.h>

#include <zmk/studio/rpc.h>

LOG_MODULE_DECLARE(zmk_studio, CONFIG_ZMK_STUDIO_LOG_LEVEL);

#define CDC_DEVICE_NODE DT_CHOSEN(zmk_studio_rpc_uart)

static const struct device *const cdc_dev = DEVICE_DT_GET(CDC_DEVICE_NODE);

/* Set between rx_start() and rx_stop(). The CDC ISR can fire before the
 * selector picks this transport, and those bytes belong to nobody: dropping
 * them is correct, because a frame is only meaningful once a client is bound.
 */
static bool rx_enabled;

static void cdc_tx_notify(struct ring_buf *tx_ring_buf, size_t written, bool msg_done,
                          void *user_data) {
    ARG_UNUSED(tx_ring_buf);
    ARG_UNUSED(written);
    ARG_UNUSED(user_data);

    /* Drain on every call instead of waiting for a half-full buffer. RPC
     * responses are small and already complete by the time we get here, and
     * holding bytes back until the next request would deadlock a client that
     * sends one request and then waits.
     */
    uart_irq_tx_enable(cdc_dev);
}

static int cdc_start_rx(void) {
    rx_enabled = true;
    uart_irq_rx_enable(cdc_dev);
    return 0;
}

static int cdc_stop_rx(void) {
    rx_enabled = false;
    uart_irq_rx_disable(cdc_dev);
    return 0;
}

static void cdc_isr(const struct device *dev, void *user_data) {
    ARG_UNUSED(user_data);

    if (!uart_irq_update(dev)) {
        return;
    }

    while (uart_irq_rx_ready(dev)) {
        if (!rx_enabled) {
            /* Host opened the port before a Studio client claimed it. Drain and
             * discard, otherwise the ring buffer fills with console noise and
             * the first real request is dropped by the framing decoder.
             */
            uint8_t discard[16];
            if (uart_fifo_read(dev, discard, sizeof(discard)) <= 0) {
                break;
            }
            continue;
        }

        struct ring_buf *rx_buf = zmk_rpc_get_rx_buf();
        uint8_t *buf;
        uint32_t claim_len = ring_buf_put_claim(rx_buf, &buf, rx_buf->size);

        if (claim_len == 0) {
            LOG_ERR("Dropping incoming RPC byte, RX buffer full. Bump "
                    "CONFIG_ZMK_STUDIO_RPC_RX_BUF_SIZE.");
            uint8_t dummy;
            if (uart_fifo_read(dev, &dummy, 1) <= 0) {
                break;
            }
            continue;
        }

        int read = uart_fifo_read(dev, buf, claim_len);
        ring_buf_put_finish(rx_buf, MAX(read, 0));

        if (read > 0) {
            zmk_rpc_rx_notify();
        } else {
            break;
        }
    }

    if (uart_irq_tx_ready(dev)) {
        struct ring_buf *tx_buf = zmk_rpc_get_tx_buf();
        uint8_t *buf;
        uint32_t claim_len = ring_buf_get_claim(tx_buf, &buf, tx_buf->size);

        if (claim_len == 0) {
            uart_irq_tx_disable(dev);
        } else {
            int sent = uart_fifo_fill(dev, buf, claim_len);

            ring_buf_get_finish(tx_buf, MAX(sent, 0));

            if (sent <= 0) {
                /* FIFO full; the next TX IRQ retries from the same offset. */
                uart_irq_tx_enable(dev);
            }
        }
    }
}

ZMK_RPC_TRANSPORT(studio_cdc, ZMK_TRANSPORT_USB, cdc_start_rx, cdc_stop_rx, NULL, cdc_tx_notify);

static int cdc_rpc_interface_init(void) {
    if (!device_is_ready(cdc_dev)) {
        LOG_ERR("Studio CDC device not ready");
        return -ENODEV;
    }

    int ret = uart_irq_callback_user_data_set(cdc_dev, cdc_isr, NULL);

    if (ret < 0) {
        LOG_ERR("Failed to set Studio CDC callback (%d)", ret);
        return ret;
    }

    return 0;
}

SYS_INIT(cdc_rpc_interface_init, POST_KERNEL, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT);
