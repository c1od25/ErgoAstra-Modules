/* SPDX-License-Identifier: MIT */
#include <errno.h>

#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/spi.h>
#include <zephyr/kernel.h>

#include "nrf24l01_hw.h"

#define RF24_NODE DT_CHOSEN(zmk_lab_rf24_radio)

static const struct spi_dt_spec bus =
    SPI_DT_SPEC_GET(RF24_NODE, SPI_OP_MODE_MASTER | SPI_WORD_SET(8) | SPI_LINES_SINGLE |
                                 SPI_TRANSFER_MSB, 0);
static const struct gpio_dt_spec ce = GPIO_DT_SPEC_GET(RF24_NODE, ce_gpios);
static const struct gpio_dt_spec csn = GPIO_DT_SPEC_GET(RF24_NODE, csn_gpios);
static const struct gpio_dt_spec irq = GPIO_DT_SPEC_GET(RF24_NODE, irq_gpios);
static struct gpio_callback irq_gpio;
static void (*notify_irq)(void);

static void on_irq(const struct device *port, struct gpio_callback *callback, uint32_t pins) {
    ARG_UNUSED(port);
    ARG_UNUSED(callback);
    ARG_UNUSED(pins);
    notify_irq();
}

int nrf24l01_hw_init(void (*irq_callback)(void)) {
    if (!spi_is_ready_dt(&bus) || !gpio_is_ready_dt(&ce) || !gpio_is_ready_dt(&csn) ||
        !gpio_is_ready_dt(&irq)) {
        return -ENODEV;
    }
    int rc = gpio_pin_configure_dt(&ce, GPIO_OUTPUT_INACTIVE);
    if (!rc) {
        rc = gpio_pin_configure_dt(&csn, GPIO_OUTPUT_HIGH);
    }
    if (!rc) {
        rc = gpio_pin_configure_dt(&irq, GPIO_INPUT);
    }
    if (rc) {
        return rc;
    }

    notify_irq = irq_callback;
    gpio_init_callback(&irq_gpio, on_irq, BIT(irq.pin));
    rc = gpio_add_callback(irq.port, &irq_gpio);
    if (rc) {
        return rc;
    }
    /* GPIO_ACTIVE_LOW makes EDGE_TO_ACTIVE a falling edge. */
    rc = gpio_pin_interrupt_configure_dt(&irq, GPIO_INT_EDGE_TO_ACTIVE);
    if (rc) {
        gpio_remove_callback(irq.port, &irq_gpio);
    }
    return rc;
}

void nrf24l01_hw_stop(void) {
    nrf24l01_hw_ce(false);
    gpio_pin_interrupt_configure_dt(&irq, GPIO_INT_DISABLE);
    gpio_remove_callback(irq.port, &irq_gpio);
}

int nrf24l01_hw_ce(bool active) { return gpio_pin_set_dt(&ce, active); }

int nrf24l01_hw_spi(const uint8_t *command, uint8_t *response, size_t length) {
    const struct spi_buf tx = {.buf = (void *)command, .len = length};
    const struct spi_buf rx = {.buf = response, .len = length};
    const struct spi_buf_set tx_set = {.buffers = &tx, .count = 1};
    const struct spi_buf_set rx_set = {.buffers = &rx, .count = 1};
    int rc = gpio_pin_set_dt(&csn, 0);
    if (rc) {
        return rc;
    }
    rc = spi_transceive_dt(&bus, &tx_set, response ? &rx_set : NULL);
    int deselect = gpio_pin_set_dt(&csn, 1);
    return rc ? rc : deselect;
}

#if CONFIG_LAB_RF24_HW_CE
#include <hal/nrf_timer.h>
#include <helpers/nrfx_gppi.h>
#include <nrfx_gpiote.h>

BUILD_ASSERT(!DT_NODE_HAS_STATUS(DT_NODELABEL(timer3), okay), "TIMER3 must be free for RF24 CE");
BUILD_ASSERT(!(DT_GPIO_FLAGS(RF24_NODE, ce_gpios) & GPIO_ACTIVE_LOW), "RF24 CE must be active high");
#define CE_PIN NRF_GPIO_PIN_MAP(DT_PROP(DT_GPIO_CTLR(RF24_NODE, ce_gpios), port), \
                               DT_GPIO_PIN(RF24_NODE, ce_gpios))
static const nrfx_gpiote_t ce_gpiote = NRFX_GPIOTE_INSTANCE(0);
static uint8_t ce_set_ppi, ce_clear_ppi;

int nrf24l01_hw_init_ce(void) {
    uint8_t channel;
    if (nrfx_gpiote_channel_alloc(&ce_gpiote, &channel) != NRFX_SUCCESS) {
        return -ENOSPC;
    }
    if (nrfx_gppi_channel_alloc(&ce_set_ppi) != NRFX_SUCCESS) {
        nrfx_gpiote_channel_free(&ce_gpiote, channel);
        return -ENOSPC;
    }
    if (nrfx_gppi_channel_alloc(&ce_clear_ppi) != NRFX_SUCCESS) {
        nrfx_gppi_channel_free(ce_set_ppi);
        nrfx_gpiote_channel_free(&ce_gpiote, channel);
        return -ENOSPC;
    }
    const nrfx_gpiote_task_config_t task = {
        .task_ch = channel,
        .polarity = NRF_GPIOTE_POLARITY_LOTOHI,
        .init_val = NRF_GPIOTE_INITIAL_VALUE_LOW,
    };
    if (nrfx_gpiote_output_configure(&ce_gpiote, CE_PIN, NULL, &task) != NRFX_SUCCESS) {
        nrfx_gppi_channel_free(ce_clear_ppi);
        nrfx_gppi_channel_free(ce_set_ppi);
        nrfx_gpiote_channel_free(&ce_gpiote, channel);
        return -EIO;
    }
    nrf_timer_mode_set(NRF_TIMER3, NRF_TIMER_MODE_TIMER);
    nrf_timer_bit_width_set(NRF_TIMER3, NRF_TIMER_BIT_WIDTH_32);
    nrf_timer_prescaler_set(NRF_TIMER3, 4); /* 16 MHz / 16 = 1 MHz */
    nrf_timer_shorts_set(NRF_TIMER3, NRF_TIMER_SHORT_COMPARE1_STOP_MASK);
    nrfx_gppi_channel_endpoints_setup(ce_set_ppi,
        nrf_timer_event_address_get(NRF_TIMER3, NRF_TIMER_EVENT_COMPARE0),
        nrfx_gpiote_set_task_address_get(&ce_gpiote, CE_PIN));
    nrfx_gppi_channel_endpoints_setup(ce_clear_ppi,
        nrf_timer_event_address_get(NRF_TIMER3, NRF_TIMER_EVENT_COMPARE1),
        nrfx_gpiote_clr_task_address_get(&ce_gpiote, CE_PIN));
    return 0;
}

void nrf24l01_hw_schedule_ce(uint32_t delay_us, uint32_t width_us) {
    nrfx_gpiote_out_task_enable(&ce_gpiote, CE_PIN);
    nrfx_gppi_channels_enable(BIT(ce_set_ppi) | BIT(ce_clear_ppi));
    nrf_timer_task_trigger(NRF_TIMER3, NRF_TIMER_TASK_CLEAR);
    delay_us = MAX(delay_us, 2U);
    nrf_timer_cc_set(NRF_TIMER3, NRF_TIMER_CC_CHANNEL0, delay_us);
    nrf_timer_cc_set(NRF_TIMER3, NRF_TIMER_CC_CHANNEL1, delay_us + width_us);
    nrf_timer_task_trigger(NRF_TIMER3, NRF_TIMER_TASK_START);
}

void nrf24l01_hw_cancel_ce(void) {
    nrfx_gppi_channels_disable(BIT(ce_set_ppi) | BIT(ce_clear_ppi));
    nrf_timer_task_trigger(NRF_TIMER3, NRF_TIMER_TASK_STOP);
    nrf_timer_event_clear(NRF_TIMER3, NRF_TIMER_EVENT_COMPARE0);
    nrf_timer_event_clear(NRF_TIMER3, NRF_TIMER_EVENT_COMPARE1);
    nrfx_gpiote_out_task_disable(&ce_gpiote, CE_PIN);
    nrf24l01_hw_ce(false);
}
#endif
