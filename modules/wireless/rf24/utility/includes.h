/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Use RF24's bulk SPI platform contract (utility/Template). CSN belongs to
 * nrf24l01_hw_spi, including the command byte and any trailing dummy bytes. */
#define RF24_LINUX
#define MINIMAL
#define _SPI spi
#define _BV(bit) (1u << (bit))
#define IF_RF24_DEBUG(x)
#define RF24_PIN_INVALID 0xffff
#define LOW 0
#define HIGH 1
#define OUTPUT 1
#define PROGMEM
#define PSTR(x) (x)
#define printf_P printf
#define strlen_P strlen
#define PRIPSTR "%s"
#define pgm_read_byte(p) (*(const uint8_t *)(p))
#define pgm_read_word(p) (*(const uint16_t *)(p))
#define pgm_read_ptr(p) (*(void *const *)(p))
typedef uint16_t rf24_gpio_pin_t;
typedef uint16_t prog_uint16_t;

extern "C" {
void digitalWrite(uint16_t pin, bool high);
void delay(unsigned ms);
void delayMicroseconds(unsigned us);
uint32_t millis(void);
void ea_spi(const uint8_t *tx, uint8_t *rx, size_t n);
}
inline void pinMode(uint16_t, int) {} // Configured by the Zephyr device tree adapter.
class SPI {
    uint8_t command;
public:
    void begin(uint16_t, uint32_t) {}
    void transfernb(char *tx, char *rx, size_t n) {
        ea_spi(reinterpret_cast<uint8_t *>(tx), reinterpret_cast<uint8_t *>(rx), n);
    }
    // RF24's only byte-wise transaction in bulk mode is ACTIVATE + argument.
    uint8_t transfer(uint8_t value) {
        if (value == 0x50) {
            command = value;
        } else {
            const uint8_t tx[] = {command, value};
            uint8_t rx[2];
            ea_spi(tx, rx, sizeof(tx));
            return rx[0];
        }
        return 0;
    }
};
