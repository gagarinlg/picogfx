/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* picogfx: text with bitmap fonts. Strings are UTF-8; '\n' starts a new line.
   The structures are those of the original interface, so fonts made with the vendor's converter can be used. */
#ifndef PGX_FONT_H
#define PGX_FONT_H
#include "pgx.h"
#ifdef __cplusplus
extern "C" {
#endif

#define PGX_ALIGNX_LEFT    0x00U
#define PGX_ALIGNX_RIGHT   0x01U
#define PGX_ALIGNX_CENTER  0x02U
#define PGX_ALIGNX_JUSTIFY 0x03U                /* wrapped lines are stretched between their words */
#define PGX_ALIGNX_MASK    0x03U
#define PGX_ALIGNY_TOP     0x00U
#define PGX_ALIGNY_BOTTOM  0x04U
#define PGX_ALIGNY_CENTER  0x08U
#define PGX_ALIGNY_JUSTIFY 0x0cU                /* the last line ends at the bottom */
#define PGX_ALIGNY_MASK    0x0cU
#define PGX_TEXT_WRAP      0x10U                /* break lines between words */

typedef struct pgx_kern_pair_s {
    uint32_t left;                              /* character before this one */
    int8_t   x_offset;
} pgx_kern_pair_t;

typedef struct pgx_glyph_s {
    uint32_t bitmapOffset;                      /* bytes; the height follows from the offset of the next glyph */
    uint8_t  width;                             /* pixels; every line begins with a new byte */
    uint8_t  xAdvance;
    int8_t   xOffset;
    int8_t   yOffset;                           /* from the base line to the top line of the bitmap, negative = above */
    uint32_t kern_offset;
    uint8_t  kern_length;
} pgx_glyph_t;

typedef struct pgx_glyph_indexed_s {
    int     bitmapOffset;
    uint8_t width;
    uint8_t xAdvance;
    int8_t  xOffset;
    int8_t  yOffset;
    int     id;
} pgx_glyph_indexed_t;

typedef struct pgx_font_range_s {
    uint32_t first, last;                       /* characters */
    const pgx_glyph_t *glyphs;
} pgx_font_range_t;                             /* the list of ranges ends with first = last = 0 or glyphs = 0 */

typedef struct pgx_font_s {
    pgx_buffer_t bo;                            /* filled by pgx_bind_font(), if base_virt is 0 */
    const pgx_font_range_t *ranges;
    const int      bitmap_size;
    const uint8_t *bitmap;
    uint32_t flags;
    uint8_t  xAdvance;                          /* for characters that the font does not have */
    uint8_t  yAdvance;                          /* distance of lines */
    uint8_t  max_ascender;
    uint8_t  bpp;                               /* 1, 2, 4 or 8 */
    const pgx_kern_pair_t     *kern_pairs;
    const pgx_glyph_indexed_t *indexed_glyphs;
} pgx_font_t;

void pgx_bind_font(pgx_font_t *font);
/* Size of a text, spaces at the end of a line included, no wider than max_w if that is above 0. With wrap, lines are broken between
   words, never within one. Returns the number of lines. */
int  pgx_string_get_bbox(const char *str, int *w, int *h, int max_w, uint32_t wrap);
/* Draw into the rectangle x, y, w, h, which cuts off what does not fit.
   Replaces blend mode, texture 1 and texture colour. An alpha below 255 in fg_col makes the text translucent. */
void pgx_print(const char *str, int x, int y, int w, int h, uint32_t fg_col, uint32_t align);
/* The same, beginning at pos_x, pos_y (relative to x, y), which afterwards hold the end of the text. A first line that does
   not fit behind pos_x begins below it. */
void pgx_print_to_position(const char *str, int *pos_x, int *pos_y, int x, int y, int w, int h, uint32_t fg_col, uint32_t align);
/* Single line, given by the numbers of the glyphs in font->indexed_glyphs */
void pgx_print_indexed(const int *ids, int id_count, int x, int y, uint32_t fg_col);
void pgx_print_char_indexed(const int id, int x, int y, uint32_t fg_col);
/* Always gives the width 0, like the original library. pgx_string_indexed_size() gives the real one. */
void pgx_string_indexed_get_bbox(const int *ids, int id_count, int *w, int *h, int max_w);
void pgx_string_indexed_size(const int *ids, int id_count, int *w, int *h);
int  pgx_font_get_x_advance(void);

#ifdef __cplusplus
}
#endif
#include "pgx_nema_names.h"
#endif
