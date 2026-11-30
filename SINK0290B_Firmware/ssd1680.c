#include "ssd1680.h"

#include <stdlib.h>
#include <string.h>

#include "hardware/gpio.h"
#include "pico/stdlib.h"

#define SSD1680_CMD_DRIVER_OUTPUT_CONTROL 0x01u
#define SSD1680_CMD_SW_RESET 0x12u
#define SSD1680_CMD_TEMP_SENSOR_CONTROL 0x18u
#define SSD1680_CMD_DISPLAY_UPDATE_CONTROL_1 0x21u
#define SSD1680_CMD_DISPLAY_UPDATE_CONTROL_2 0x22u
#define SSD1680_CMD_MASTER_ACTIVATION 0x20u
#define SSD1680_CMD_WRITE_RAM 0x24u
#define SSD1680_CMD_WRITE_RAM_PREVIOUS 0x26u
#define SSD1680_CMD_WRITE_VCOM 0x2cu
#define SSD1680_CMD_WRITE_LUT_REGISTER 0x32u
#define SSD1680_CMD_BORDER_WAVEFORM 0x3cu
#define SSD1680_CMD_LUT_END_OPTION 0x3fu
#define SSD1680_CMD_GATE_VOLTAGE 0x03u
#define SSD1680_CMD_SOURCE_VOLTAGE 0x04u
#define SSD1680_CMD_SET_RAM_X_RANGE 0x44u
#define SSD1680_CMD_SET_RAM_Y_RANGE 0x45u
#define SSD1680_CMD_SET_RAM_X_COUNTER 0x4eu
#define SSD1680_CMD_SET_RAM_Y_COUNTER 0x4fu
#define SSD1680_CMD_DATA_ENTRY_MODE 0x11u

#define SSD1680_UPDATE_FULL 0xf7u
#define SSD1680_POWER_ON 0xc0u
#define SSD1680_UPDATE_PARTIAL_AGGRESSIVE 0x0cu
#define SSD1680_UPDATE_PARTIAL_STANDARD 0xfcu

// Experimental minimum-length differential waveform derived from the
// Waveshare 2.9-inch V2 LUT. It keeps both active transition groups but runs
// each once at the fastest known valid frame-rate code (125 Hz).
static const uint8_t partial_lut[] = {
    // Voltage waveforms: one 12-group row per previous/current pixel state.
    // Each byte contains phases A/B/C/D as four 2-bit voltage codes:
    // 0 = neutral, 1 = positive, 2 = negative, 3 = secondary positive.
    // Only phase A of groups 0 and 1 is enabled by the timing section below.
    // LUT0: previous 0, current 0.
    0x00, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    // LUT1: previous 0, current 1.
    0x80, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    // LUT2: previous 1, current 0.
    0x40, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    // LUT3: previous 1, current 1.
    0x00, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    // LUT4: unused by the monochrome differential update.
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,

    // Timing per group: TP_A, TP_B, SR_AB, TP_C, TP_D, SR_CD, RP.
    // Groups 0 and 1 run phase A for one frame; every other phase is skipped.
    0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    // Groups 2-11 are disabled.
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    // Frame-rate code 5 (~125 Hz) for groups 0-11.
    0x55, 0x55, 0x55, 0x55, 0x55, 0x55,
    // Normal gate scanning, no all-gates-on phases.
    0x00, 0x00, 0x00
};

_Static_assert(sizeof(partial_lut) == 153u, "SSD1680 partial LUT must be 153 bytes");

static uint32_t elapsed_us(absolute_time_t started)
{
    return (uint32_t)absolute_time_diff_us(started, get_absolute_time());
}

static void write_command(ssd1680_t *display, uint8_t command)
{
    gpio_put(display->pin_dc, 0);
    gpio_put(display->pin_cs, 0);
    spi_write_blocking(display->spi, &command, 1);
    gpio_put(display->pin_cs, 1);
}

static void write_data(ssd1680_t *display, const uint8_t *data, size_t length)
{
    gpio_put(display->pin_dc, 1);
    gpio_put(display->pin_cs, 0);
    spi_write_blocking(display->spi, data, length);
    gpio_put(display->pin_cs, 1);
}

static void write_data_byte(ssd1680_t *display, uint8_t data)
{
    write_data(display, &data, 1);
}

static bool wait_idle(ssd1680_t *display, uint32_t timeout_ms)
{
    absolute_time_t deadline = make_timeout_time_ms(timeout_ms);
    while (gpio_get(display->pin_busy))
    {
        if (absolute_time_diff_us(get_absolute_time(), deadline) <= 0)
        {
            return false;
        }
        sleep_ms(1);
    }
    return true;
}

static void set_full_window(ssd1680_t *display)
{
    static const uint8_t x_range[] = {0x00, (SSD1680_WIDTH / 8u) - 1u};
    static const uint8_t y_range[] = {
        0x00, 0x00,
        (SSD1680_HEIGHT - 1u) & 0xffu,
        (SSD1680_HEIGHT - 1u) >> 8u
    };
    static const uint8_t y_start[] = {0x00, 0x00};

    write_command(display, SSD1680_CMD_DATA_ENTRY_MODE);
    write_data_byte(display, 0x03); // X/Y increment.
    write_command(display, SSD1680_CMD_SET_RAM_X_RANGE);
    write_data(display, x_range, sizeof(x_range));
    write_command(display, SSD1680_CMD_SET_RAM_Y_RANGE);
    write_data(display, y_range, sizeof(y_range));
    write_command(display, SSD1680_CMD_SET_RAM_X_COUNTER);
    write_data_byte(display, 0x00);
    write_command(display, SSD1680_CMD_SET_RAM_Y_COUNTER);
    write_data(display, y_start, sizeof(y_start));
}

static void write_ram(ssd1680_t *display, uint8_t command)
{
    set_full_window(display);
    write_command(display, command);
    write_data(display, display->buffer, display->bufsize);
}

static bool activate(ssd1680_t *display,
                     uint8_t mode,
                     uint32_t timeout_ms,
                     uint32_t *busy_us)
{
    write_command(display, SSD1680_CMD_DISPLAY_UPDATE_CONTROL_2);
    write_data_byte(display, mode);

    absolute_time_t busy_started = get_absolute_time();
    write_command(display, SSD1680_CMD_MASTER_ACTIVATION);
    bool result = wait_idle(display, timeout_ms);
    if (busy_us != NULL)
    {
        *busy_us = elapsed_us(busy_started);
    }
    return result;
}

static bool refresh(ssd1680_t *display, uint8_t mode, uint32_t timeout_ms)
{
    display->busy_us = 0;
    if (display->aggressive_lut && mode == SSD1680_UPDATE_PARTIAL_AGGRESSIVE)
    {
        // A full refresh reloads OTP settings. Restore the complete aggressive
        // waveform configuration before every partial update.
        write_command(display, SSD1680_CMD_WRITE_LUT_REGISTER);
        write_data(display, partial_lut, sizeof(partial_lut));
        write_command(display, SSD1680_CMD_LUT_END_OPTION);
        write_data_byte(display, 0x07); // No extra end-of-waveform scan.
        write_command(display, SSD1680_CMD_GATE_VOLTAGE);
        write_data_byte(display, 0x17);
        static const uint8_t source_voltage[] = {0x4b, 0x4b, 0x3a}; // +17 V, +17 V, -17 V.
        write_command(display, SSD1680_CMD_SOURCE_VOLTAGE);
        write_data(display, source_voltage, sizeof(source_voltage));
        write_command(display, SSD1680_CMD_WRITE_VCOM);
        write_data_byte(display, 0x36); // Preserve the Waveshare panel's VCOM setting.

        if (!display->power_is_on)
        {
            if (!activate(display, SSD1680_POWER_ON, 1000, NULL))
            {
                return false;
            }
            display->power_is_on = true;
        }

        return activate(display, SSD1680_UPDATE_PARTIAL_AGGRESSIVE, timeout_ms, &display->busy_us);
    }

    bool result = activate(display, mode, timeout_ms, &display->busy_us);
    display->power_is_on = false;
    return result;
}

bool ssd1680_init(ssd1680_t *display,
                  spi_inst_t *spi,
                  uint32_t spi_baud_hz,
                  bool aggressive_lut,
                  unsigned int pin_cs,
                  unsigned int pin_sck,
                  unsigned int pin_mosi,
                  unsigned int pin_reset,
                  unsigned int pin_dc,
                  unsigned int pin_busy)
{
    memset(display, 0, sizeof(*display));
    display->spi = spi;
    display->bufsize = SSD1680_BUFFER_SIZE;
    display->aggressive_lut = aggressive_lut;
    display->pin_cs = pin_cs;
    display->pin_reset = pin_reset;
    display->pin_dc = pin_dc;
    display->pin_busy = pin_busy;
    display->buffer = malloc(display->bufsize);
    if (display->buffer == NULL)
    {
        return false;
    }

    spi_init(display->spi, spi_baud_hz);
    spi_set_format(display->spi, 8, SPI_CPOL_0, SPI_CPHA_0, SPI_MSB_FIRST);
    gpio_set_function(pin_sck, GPIO_FUNC_SPI);
    gpio_set_function(pin_mosi, GPIO_FUNC_SPI);

    gpio_init(display->pin_cs);
    gpio_init(display->pin_dc);
    gpio_init(display->pin_reset);
    gpio_init(display->pin_busy);
    gpio_set_dir(display->pin_cs, GPIO_OUT);
    gpio_set_dir(display->pin_dc, GPIO_OUT);
    gpio_set_dir(display->pin_reset, GPIO_OUT);
    gpio_set_dir(display->pin_busy, GPIO_IN);
    gpio_put(display->pin_cs, 1);
    gpio_put(display->pin_reset, 1);

    gpio_put(display->pin_reset, 0);
    sleep_ms(10);
    gpio_put(display->pin_reset, 1);
    sleep_ms(10);

    write_command(display, SSD1680_CMD_SW_RESET);
    sleep_ms(10);
    if (!wait_idle(display, 2000))
    {
        return false;
    }

    static const uint8_t driver_output[] = {0x27, 0x01, 0x00}; // 296 gates.
    write_command(display, SSD1680_CMD_DRIVER_OUTPUT_CONTROL);
    write_data(display, driver_output, sizeof(driver_output));
    write_command(display, SSD1680_CMD_BORDER_WAVEFORM);
    write_data_byte(display, 0x05);

    // RAM2 contains the previous image used by differential partial refresh.
    static const uint8_t update_control[] = {0x00, 0x80};
    write_command(display, SSD1680_CMD_DISPLAY_UPDATE_CONTROL_1);
    write_data(display, update_control, sizeof(update_control));
    write_command(display, SSD1680_CMD_TEMP_SENSOR_CONTROL);
    write_data_byte(display, 0x80); // Internal temperature sensor.
    set_full_window(display);
    ssd1680_fill(display, true);
    return true;
}

void ssd1680_fill(ssd1680_t *display, bool white)
{
    memset(display->buffer, white ? 0xff : 0x00, display->bufsize);
}

bool ssd1680_clear(ssd1680_t *display)
{
    ssd1680_fill(display, true);
    write_ram(display, SSD1680_CMD_WRITE_RAM_PREVIOUS);
    write_ram(display, SSD1680_CMD_WRITE_RAM);
    return refresh(display, SSD1680_UPDATE_FULL, 10000);
}

bool ssd1680_show(ssd1680_t *display, bool full_refresh)
{
    write_ram(display, SSD1680_CMD_WRITE_RAM);
    uint8_t partial_mode = display->aggressive_lut
                               ? SSD1680_UPDATE_PARTIAL_AGGRESSIVE
                               : SSD1680_UPDATE_PARTIAL_STANDARD;
    bool result = refresh(display,
                          full_refresh ? SSD1680_UPDATE_FULL : partial_mode,
                          full_refresh ? 10000 : 3000);

    // Current image becomes the previous image for the next differential update.
    write_ram(display, SSD1680_CMD_WRITE_RAM_PREVIOUS);
    return result;
}
