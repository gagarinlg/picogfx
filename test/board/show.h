/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* Shows the test pictures three times as large on the display of the board, with their names. Only for main.c, with -DSHOW.
 *
 * STM32U5G9J-DK2: the display is set up here. STM32H7S78-DK: its frame buffer lies in an external memory; both are set up by the
 * firmware in the flash, which runs for a few seconds before board.py loads the test program. Without such a firmware nothing is shown.
 */
#ifndef SHOW_H
#define SHOW_H

#include <stdbool.h>
#include <stdint.h>

#include "pgx.h"

#define SHOW_REG(address) (*(volatile uint32_t *)(address))

#if defined(PGX_PORT_STM32U5G9)
#define SHOW_LTDC 0x40016800u
#else
#define SHOW_LTDC 0x50001000u
#endif

enum show_size_e {
    SHOW_PICTURE = 128,
    SHOW_ZOOM = 3,
    SHOW_LABEL = 40,                    /* height of the line with the name */
    SHOW_RGB565 = 2                     /* pixel format of the LTDC */
};

typedef struct show_target_s {
    uint32_t address;
    int width;
    int height;
    int stride;                         /* bytes */
} show_target_t;

static show_target_t show_target;

/* 5 x 7 pixels, one byte per column, lowest bit on top */
static const uint8_t show_glyphs[37][5] = {
    { 0x3e, 0x51, 0x49, 0x45, 0x3e }, { 0x00, 0x42, 0x7f, 0x40, 0x00 }, { 0x42, 0x61, 0x51, 0x49, 0x46 }, { 0x21, 0x41, 0x45, 0x4b, 0x31 },
    { 0x18, 0x14, 0x12, 0x7f, 0x10 }, { 0x27, 0x45, 0x45, 0x45, 0x39 }, { 0x3c, 0x4a, 0x49, 0x49, 0x30 }, { 0x01, 0x71, 0x09, 0x05, 0x03 },
    { 0x36, 0x49, 0x49, 0x49, 0x36 }, { 0x06, 0x49, 0x49, 0x29, 0x1e }, { 0x20, 0x54, 0x54, 0x54, 0x78 }, { 0x7f, 0x48, 0x44, 0x44, 0x38 },
    { 0x38, 0x44, 0x44, 0x44, 0x20 }, { 0x38, 0x44, 0x44, 0x48, 0x7f }, { 0x38, 0x54, 0x54, 0x54, 0x18 }, { 0x08, 0x7e, 0x09, 0x01, 0x02 },
    { 0x0c, 0x52, 0x52, 0x52, 0x3e }, { 0x7f, 0x08, 0x04, 0x04, 0x78 }, { 0x00, 0x44, 0x7d, 0x40, 0x00 }, { 0x20, 0x40, 0x44, 0x3d, 0x00 },
    { 0x7f, 0x10, 0x28, 0x44, 0x00 }, { 0x00, 0x41, 0x7f, 0x40, 0x00 }, { 0x7c, 0x04, 0x18, 0x04, 0x78 }, { 0x7c, 0x08, 0x04, 0x04, 0x78 },
    { 0x38, 0x44, 0x44, 0x44, 0x38 }, { 0x7c, 0x14, 0x14, 0x14, 0x08 }, { 0x08, 0x14, 0x14, 0x18, 0x7c }, { 0x7c, 0x08, 0x04, 0x04, 0x08 },
    { 0x48, 0x54, 0x54, 0x54, 0x20 }, { 0x04, 0x3f, 0x44, 0x40, 0x20 }, { 0x3c, 0x40, 0x40, 0x20, 0x7c }, { 0x1c, 0x20, 0x40, 0x20, 0x1c },
    { 0x3c, 0x40, 0x30, 0x40, 0x3c }, { 0x44, 0x28, 0x10, 0x28, 0x44 }, { 0x0c, 0x50, 0x50, 0x50, 0x3c }, { 0x44, 0x64, 0x54, 0x4c, 0x44 },
    { 0x40, 0x40, 0x40, 0x40, 0x40 }
};

#if defined(PGX_PORT_STM32U5G9)
static void show_pin(char port, int pin, uint32_t function)
{
    const uint32_t gpio = 0x42020000u + 0x400u * (uint32_t)(port - 'A'), two = 2u * (uint32_t)pin, four = 4u * ((uint32_t)pin & 7u);
    const uint32_t alternate = gpio + 0x20u + 4u * ((uint32_t)pin >> 3);

    SHOW_REG(gpio + 8) |= 1u << two;                                                    /* medium speed */
    SHOW_REG(alternate) = (SHOW_REG(alternate) & ~(15u << four)) | function << four;
    SHOW_REG(gpio) = (SHOW_REG(gpio) & ~(3u << two)) | (function ? 2u : 1u) << two;     /* function 0: output */
}

static void show_display_on(void)
{
    enum place_e { WIDTH = 800, HEIGHT = 480, SIDE = 480, LEFT = 12 + (WIDTH - SIDE) / 2 };
    const uint32_t rcc = 0x46020c00u, power = 0x46020800u, layer = SHOW_LTDC + 0x84u;

    show_target = (show_target_t){ 0x20270000u, SIDE, SIDE, SIDE * 2 };                 /* SRAM6 */

    SHOW_REG(rcc + 0x94) |= 1u << 2;                                                    /* power control */
    (void)SHOW_REG(rcc + 0x94);
    SHOW_REG(power + 0x0c) |= 3u << 16;                                                 /* the PLL needs the highest voltage range */
    while (!(SHOW_REG(power + 0x0c) >> 15 & 1u)) { }

    SHOW_REG(rcc) |= 1u << 8;                                                           /* HSI16 */
    while (!(SHOW_REG(rcc) >> 10 & 1u)) { }

    SHOW_REG(rcc + 0x30) = 2u | 3u << 8 | 1u << 18;                                     /* PLL3: 16 MHz / 4 * 125 / 20 = 25 MHz */
    SHOW_REG(rcc + 0x3c) = 124u | 7u << 9 | 7u << 16 | 19u << 24;
    SHOW_REG(rcc) |= 1u << 28;
    while (!(SHOW_REG(rcc) >> 29 & 1u)) { }

    SHOW_REG(rcc + 0x8c) |= 0xffu;                                                      /* GPIO A to H */
    SHOW_REG(rcc + 0x90) |= 1u << 30 | 1u << 31;                                        /* SRAM */
    SHOW_REG(rcc + 0xa4) |= 1u << 26;                                                   /* LTDC */
    (void)SHOW_REG(rcc + 0xa4);

    show_pin('B', 9, 7);
    show_pin('B', 2, 8);
    show_pin('C', 6, 7);
    show_pin('C', 7, 7);
    show_pin('C', 8, 8);
    show_pin('C', 9, 8);
    for (int i = 0; i < 16; i++) {
        if (0xff4bu >> i & 1u)
            show_pin('D', i, 8);
        if (0xff81u >> i & 1u)
            show_pin('E', i, 8);
    }

    SHOW_REG(SHOW_LTDC + 0x08) = 3u << 16 | 3u;                                         /* RK050HR18: 800 x 480 */
    SHOW_REG(SHOW_LTDC + 0x0c) = 11u << 16 | 11u;
    SHOW_REG(SHOW_LTDC + 0x10) = (11u + WIDTH) << 16 | (11u + HEIGHT);
    SHOW_REG(SHOW_LTDC + 0x14) = (19u + WIDTH) << 16 | (19u + HEIGHT);
    SHOW_REG(SHOW_LTDC + 0x2c) = 0;

    SHOW_REG(layer + 0x04) = (uint32_t)(LEFT + SIDE - 1) << 16 | LEFT;
    SHOW_REG(layer + 0x08) = (11u + HEIGHT) << 16 | 12u;
    SHOW_REG(layer + 0x10) = SHOW_RGB565;
    SHOW_REG(layer + 0x14) = 255;
    SHOW_REG(layer + 0x1c) = 0x607;
    SHOW_REG(layer + 0x28) = show_target.address;
    SHOW_REG(layer + 0x2c) = (uint32_t)show_target.stride << 16 | (uint32_t)(show_target.stride + 3);
    SHOW_REG(layer + 0x30) = SIDE;
    SHOW_REG(layer) = 1;

    SHOW_REG(SHOW_LTDC + 0x24) = 1;
    SHOW_REG(SHOW_LTDC + 0x18) |= 1;

    show_pin('E', 4, 0);                                                                /* display and backlight on */
    show_pin('E', 6, 0);
    SHOW_REG(0x42021018u) = 1u << 4 | 1u << 6;
}
#else
/* Takes over the display from the firmware: only its memory and its frame buffer are used, everything else is stopped. */
static void show_display_on(void)
{
    const uint32_t rcc = 0x58024400u, layer = SHOW_LTDC + 0x84u;

    if (!(SHOW_REG(rcc + 0x144) >> 1 & 1u) || !(SHOW_REG(SHOW_LTDC + 0x18) & 1u) || SHOW_REG(layer + 0x10) != SHOW_RGB565)
        return;

    const uint32_t position = SHOW_REG(layer + 0x04);

    SHOW_REG(SHOW_LTDC + 0x34) = 0;                                                     /* no interrupts */
    show_target.address = SHOW_REG(layer + 0x28);
    show_target.width = (int)((position >> 16 & 0xfffu) - (position & 0xfffu)) + 1;
    show_target.height = (int)(SHOW_REG(layer + 0x30) & 0x7ffu);
    show_target.stride = (int)(SHOW_REG(layer + 0x2c) >> 16 & 0x1fffu);
}
#endif

static void show_fill(uint16_t color)
{
    for (int y = 0; y < show_target.height; y++) {
        volatile uint16_t *row = (volatile uint16_t *)(uintptr_t)(show_target.address + (uint32_t)(y * show_target.stride));

        for (int x = 0; x < show_target.width; x++)
            row[x] = color;
    }
}

static void show_text(const char *text, int x, int y)
{
    enum { ZOOM = 3, ADVANCE = 6 * ZOOM };

    for (; *text; text++, x += ADVANCE) {
        const char c = *text;
        const bool blank = c == ' ';
        const int glyph = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'z' ? c - 'a' + 10 : 36;

        for (int v = 0; v < 8 * ZOOM; v++) {
            volatile uint16_t *row = (volatile uint16_t *)(uintptr_t)(show_target.address + (uint32_t)((y + v) * show_target.stride));

            for (int u = 0; u < 5 * ZOOM; u++)
                row[x + u] = !blank && show_glyphs[glyph][u / ZOOM] >> v / ZOOM & 1 ? 0xffff : 0;
        }
    }
}

static void show_init(void)
{
    show_display_on();
    if (show_target.address)
        show_fill(0);
}

/* The processor copies: nothing of the state of the library or the GPU changes between two tests. */
static void show_picture(const uint8_t *picture, const char *name)
{
    if (!show_target.address)
        return;

    const int side = SHOW_PICTURE * SHOW_ZOOM, left = (show_target.width - side) / 2, top = (show_target.height - side - SHOW_LABEL) / 2;

    for (int y = 0; y < side; y++) {
        const uint8_t *source = picture + y / SHOW_ZOOM * SHOW_PICTURE * 4;
        volatile uint16_t *row = (volatile uint16_t *)(uintptr_t)(show_target.address + (uint32_t)((top + y) * show_target.stride)) + left;

        for (int x = 0; x < SHOW_PICTURE; x++, source += 4) {
            const uint16_t color = (uint16_t)(source[0] >> 3 << 11 | source[1] >> 2 << 5 | source[2] >> 3);

            for (int i = 0; i < SHOW_ZOOM; i++)
                *row++ = color;
        }
    }

    show_text("                ", left, top + side + 12);
    show_text(name, left, top + side + 12);
}

#endif
