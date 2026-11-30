#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "pico/binary_info.h"
#include "pico/multicore.h"
#include "pico/stdlib.h"
#include "pico/util/queue.h"

#include "ssd1680.h"

#define VIDEO_WIDTH 296u
#define VIDEO_HEIGHT 128u
#define FRAME_BYTES ((VIDEO_WIDTH * VIDEO_HEIGHT) / 8u)

#define EPD_SPI spi0
#define EPD_SPI_HZ 10000000u
#define EPD_PIN_CS 1u
#define EPD_PIN_SCK 2u
#define EPD_PIN_MOSI 3u
#define EPD_PIN_RESET 4u
#define EPD_PIN_DC 5u
#define EPD_PIN_BUSY 6u

#define FRAME_QUEUE_DEPTH 3u
#define FULL_REFRESH_INTERVAL 0u
#define VIDEO_INVERT 0
#define SSD1680_AGGRESSIVE_LUT 1

#define FRAME_ESCAPE 0x69u
#define FRAME_START 0x01u

_Static_assert(FRAME_BYTES == SSD1680_BUFFER_SIZE, "Video and display frame sizes must match");

static queue_t frame_queue;
static volatile uint32_t rx_frames_dropped;

static uint8_t queued_frame[FRAME_BYTES];
static ssd1680_t display;

static void usb_receive_loop(void);

static bool video_pixel_is_set(const uint8_t *frame, uint32_t x, uint32_t y)
{
    uint32_t pixel = y * VIDEO_WIDTH + x;
    return (frame[pixel >> 3u] & (0x80u >> (pixel & 7u))) != 0;
}

static void pack_landscape_frame_for_ssd1680_ram(const uint8_t *source,
                                                  uint8_t *destination)
{
    memset(destination, 0x00, FRAME_BYTES);

    // The video is row-major 296x128, matching the panel's physical landscape
    // orientation. SSD1680 RAM is still addressed as 128 columns x 296 rows,
    // with 16 bytes per row. This is a RAM-layout conversion, not an image
    // orientation correction.
    for (uint32_t source_y = 0; source_y < VIDEO_HEIGHT; ++source_y)
    {
        for (uint32_t source_x = 0; source_x < VIDEO_WIDTH; ++source_x)
        {
            bool source_set = video_pixel_is_set(source, source_x, source_y);
            bool epd_white = VIDEO_INVERT ? !source_set : source_set;
            if (!epd_white)
            {
                continue;
            }

            // Map one landscape source row onto one SSD1680 RAM column.
            // Reversing source_x matches the panel's gate scan direction.
            uint32_t epd_x = source_y;                         // 0..127
            uint32_t epd_y = (VIDEO_WIDTH - 1u) - source_x;   // 0..295
            uint32_t output_byte = epd_y * (SSD1680_WIDTH / 8u) + (epd_x >> 3u);
            destination[output_byte] |= 0x80u >> (epd_x & 7u);
        }
    }
}

int main(void)
{
    bi_decl(bi_program_description("SINK0290B Video Over USB"));
    stdio_init_all();
    sleep_ms(500);

    queue_init(&frame_queue, FRAME_BYTES, FRAME_QUEUE_DEPTH);
    multicore_launch_core1(usb_receive_loop);

    printf("SINK0290B init\n");
    bool display_ready = ssd1680_init(&display,
                                      EPD_SPI,
                                      EPD_SPI_HZ,
                                      SSD1680_AGGRESSIVE_LUT,
                                      EPD_PIN_CS,
                                      EPD_PIN_SCK,
                                      EPD_PIN_MOSI,
                                      EPD_PIN_RESET,
                                      EPD_PIN_DC,
                                      EPD_PIN_BUSY) &&
                         ssd1680_clear(&display);
    if (!display_ready)
    {
        printf("EPD init timeout; check BUSY and wiring\n");
    }
    else
    {
        printf("EPD ready\n");
    }

    uint32_t frames_displayed = 0;
    uint32_t stale_frames_dropped = 0;
    uint32_t partial_refreshes = 0;
    uint64_t busy_us_total = 0;
    absolute_time_t stats_start = get_absolute_time();

    while (true)
    {
        bool have_frame = queue_try_remove(&frame_queue, queued_frame);
        if (have_frame)
        {
            // Keep latency bounded: display the newest queued frame.
            while (queue_try_remove(&frame_queue, queued_frame))
            {
                ++stale_frames_dropped;
            }

            if (!display_ready)
            {
                continue;
            }

            pack_landscape_frame_for_ssd1680_ram(queued_frame, display.buffer);

            bool full_refresh = FULL_REFRESH_INTERVAL != 0u &&
                                partial_refreshes + 1u >= FULL_REFRESH_INTERVAL;
            bool refreshed = ssd1680_show(&display, full_refresh);
            if (!refreshed)
            {
                printf("EPD refresh timeout\n");
            }

            partial_refreshes = full_refresh ? 0u : partial_refreshes + 1u;
            busy_us_total += display.busy_us;
            ++frames_displayed;
        }
        else
        {
            tight_loop_contents();
        }

        int64_t stats_elapsed_us = absolute_time_diff_us(stats_start, get_absolute_time());
        if (stats_elapsed_us >= 1000000)
        {
            uint32_t fps_x100 = (uint32_t)(((uint64_t)frames_displayed * 100000000u) /
                                           (uint64_t)stats_elapsed_us);
            uint32_t sample_count = frames_displayed == 0u ? 1u : frames_displayed;
            printf("FPS:%lu.%02lu RX_DROP:%lu STALE:%lu BUSY_US:%lu\n",
                   (unsigned long)(fps_x100 / 100u),
                   (unsigned long)(fps_x100 % 100u),
                   (unsigned long)rx_frames_dropped,
                   (unsigned long)stale_frames_dropped,
                   (unsigned long)(busy_us_total / sample_count));
            frames_displayed = 0;
            rx_frames_dropped = 0;
            stale_frames_dropped = 0;
            busy_us_total = 0;
            stats_start = get_absolute_time();
        }
    }
}

static void usb_receive_loop(void)
{
    static uint8_t receive_frame[FRAME_BYTES];
    size_t receive_index = 0;
    bool escape_pending = false;
    bool in_frame = false;

    while (true)
    {
        int input = getchar_timeout_us(1);
        if (input == PICO_ERROR_TIMEOUT)
        {
            tight_loop_contents();
            continue;
        }

        uint8_t byte = (uint8_t)input;
        if (!escape_pending && byte == FRAME_ESCAPE)
        {
            escape_pending = true;
            continue;
        }

        if (escape_pending)
        {
            escape_pending = false;
            if (byte == FRAME_START)
            {
                receive_index = 0;
                in_frame = true;
                continue;
            }
        }

        if (!in_frame)
        {
            continue;
        }

        receive_frame[receive_index++] = byte;
        if (receive_index == FRAME_BYTES)
        {
            if (!queue_try_add(&frame_queue, receive_frame))
            {
                ++rx_frames_dropped;
            }
            receive_index = 0;
            in_frame = false;
        }
    }
}
