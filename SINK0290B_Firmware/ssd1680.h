#ifndef SSD1680_H
#define SSD1680_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "hardware/spi.h"

#define SSD1680_WIDTH 128u
#define SSD1680_HEIGHT 296u
#define SSD1680_BUFFER_SIZE ((SSD1680_WIDTH * SSD1680_HEIGHT) / 8u)

typedef struct
{
    spi_inst_t *spi;
    uint8_t *buffer;
    size_t bufsize;
    unsigned int pin_cs;
    unsigned int pin_reset;
    unsigned int pin_dc;
    unsigned int pin_busy;
    uint32_t busy_us;
    bool power_is_on;
    bool aggressive_lut;
} ssd1680_t;

bool ssd1680_init(ssd1680_t *display,
                  spi_inst_t *spi,
                  uint32_t spi_baud_hz,
                  bool aggressive_lut,
                  unsigned int pin_cs,
                  unsigned int pin_sck,
                  unsigned int pin_mosi,
                  unsigned int pin_reset,
                  unsigned int pin_dc,
                  unsigned int pin_busy);

bool ssd1680_clear(ssd1680_t *display);
bool ssd1680_show(ssd1680_t *display, bool full_refresh);
void ssd1680_fill(ssd1680_t *display, bool white);

#endif
