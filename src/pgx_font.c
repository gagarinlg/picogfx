/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* Text with bitmap fonts. */
#if defined(__GNUC__) && !defined(__clang__)
/* whatever the project is built with; and no calls of memcpy() and memset(), which may be slow, in place of loops */
#pragma GCC optimize("O3", "no-tree-loop-distribute-patterns", "align-functions=16")
#endif

#include "pgx_internal.h"
#include "pgx_font.h"

static PGX_THREAD_LOCAL pgx_font_t* font;

/* Next character of a UTF-8 string, 0 at the end. As in the original library only the first byte decides how many bytes
   belong to the character, and a byte that cannot be first counts without its highest bit. */
int pgx_i_utf8(const char** s) {
    const uint8_t* p = (const uint8_t*)*s;
    const uint32_t lead = *p;
    if (lead < 0x80) {
        *s += lead != 0;
        return (int)lead;
    }

    p++;
    uint32_t c = lead & 0x7f;
    if (lead >= 0xc0 && lead < 0xf8) {
        int n = lead >= 0xf0 ? 3 : lead >= 0xe0 ? 2 : 1;
        c = lead & (0x3fu >> n);
        for (; n; n--) {
            c <<= 6;
            if (*p) /* the original reads beyond the end of a text that is cut off */
                c |= *p++ & 0x3fu;
        }
    }

    *s = (const char*)p;

    return (int)(c <= ' ' ? c | PGX_I_NO_BREAK : c);
}

void pgx_bind_font(pgx_font_t* f) {
    font = f;
    if (!f)
        return;

    if (!f->bo.base_virt && f->bitmap) { /* read the bitmaps where they are */
        f->bo.size = f->bitmap_size;
        f->bo.base_virt = (void*)(uintptr_t)f->bitmap;
        f->bo.base_phys = (uintptr_t)f->bitmap;
    }
}

int pgx_font_get_x_advance(void) {
    if (!font) {
        pgx_i_error(PGX_ERR_NO_BOUND_FONT);
        return 0;
    }

    return font->xAdvance;
}

/* ------------------------------------------------------------------ glyphs */
static const pgx_glyph_t* find(int c, const pgx_font_range_t** range) {
    const uint32_t code = PGX_I_CODE(c);

    for (const pgx_font_range_t* r = font->ranges; r && r->glyphs; r++)
        if (code >= r->first && code <= r->last) {
            *range = r;
            return &r->glyphs[code - r->first];
        }
    return 0;
}

#define NO_LIMIT 0xffffff /* width of a line */

PGX_INLINE int kerned(const pgx_glyph_t* g, int last) {
    int x = g->xAdvance;
    if (font->kern_pairs)
        for (int i = 0; i < g->kern_length; i++)
            if (font->kern_pairs[g->kern_offset + (uint32_t)i].left == PGX_I_CODE(last))
                x += font->kern_pairs[g->kern_offset + (uint32_t)i].x_offset;

    return x;
}

static int advance(int c, int last) {
    const pgx_font_range_t* r;
    const pgx_glyph_t* g = find(c, &r);

    return g ? kerned(g, last) : font->xAdvance;
}

static void begin(uint32_t color) {
    if (color >> 24 == 255)
        pgx_set_blend_blit(PGX_BL_SRC_OVER | PGX_BLOP_SRC_PREMULT);
    else {
        pgx_set_blend_blit(PGX_BL_SIMPLE | PGX_BLOP_MODULATE_A);
        pgx_set_const_color(color);
    }

    pgx_set_tex_color(color);
}

/* The rectangle of the text, which cuts letters off. */
typedef struct text_box_s {
    int x0, y0, x1, y1;
} text_box;

static void draw(uint32_t offset, uint32_t end, int width, int x, int y, const text_box* box) {
    static const uint8_t formats[9] = {0, PGX_A1, PGX_A2, 0, PGX_A4, 0, 0, 0, PGX_A8};
    uint8_t format = font->bpp <= 8 ? formats[font->bpp] : 0;
    int stride = (width * font->bpp + 7) / 8;
    if (!format || stride <= 0 || end <= offset)
        return;

    int h = (int)(end - offset) / stride;

    bool cut = false;
    int x0 = x, y0 = y, x1 = x + width, y1 = y + h;
    if (box) {
        cut = x0 < box->x0 || y0 < box->y0 || x1 > box->x1 || y1 > box->y1;
        x0 = pgx_i_max(x0, box->x0);
        y0 = pgx_i_max(y0, box->y0);
        x1 = pgx_i_min(x1, box->x1);
        y1 = pgx_i_min(y1, box->y1);
        if (x0 >= x1 || y0 >= y1)
            return;
    }

    pgx_bind_src_tex(font->bo.base_phys + offset, (uint32_t)width, (uint32_t)h, format, stride, PGX_FILTER_PS);
    if (cut)
        pgx_blit_subrect(x0, y0, x1 - x0, y1 - y0, x0 - x, y0 - y);
    else
        pgx_blit(x, y);
}

/* The bitmap of a glyph ends where the next one begins. The last glyph of a range has no neighbour in the table. */
static uint32_t bitmap_end(const pgx_font_range_t* range, const pgx_glyph_t* g) {
    uint32_t end = (uint32_t)font->bitmap_size;
    if (g != &range->glyphs[range->last - range->first])
        return pgx_min2(g[1].bitmapOffset, end);

    for (const pgx_font_range_t* r = font->ranges; r->glyphs; r++) {
        uint32_t o = r->glyphs[0].bitmapOffset;
        if (o > g->bitmapOffset && o < end)
            end = o;
    }

    return end;
}

/* ------------------------------------------------------------------ lines */
typedef struct line_s {
    const char *end, *next; /* first character that is not drawn; beginning of the next line, 0 = none */
    int width, spaces;
    bool ends_line; /* the text ends with a line feed */
} line;

/* The line up to its end, without its width */
static line whole_line(const char* s, int x) {
    line l = {s, 0, x, 0, false};
    for (;;) {
        l.end = s;
        const int c = (uint8_t)*s < 0x80 ? *s++ : pgx_i_utf8(&s);
        if (!c)
            return l;

        if (c == '\n') {
            if (*s)
                l.next = s;
            else
                l.ends_line = true;
            return l;
        }
    }
}

/* One line from s on, which begins at x. A word belongs to the line with one space behind it, even if that space is too
   much, and a word that is wider than a line is not split. The width includes the spaces at the end. */
static line measure(const char* s, int x, int max_w, bool wrap) {
    line l = {s, 0, x, 0, false};
    wrap = wrap && max_w > 0;
    int last = 0;

    for (;;) {
        const char* const word = s;
        const int begin = l.width;
        int c;

        for (;;) {
            const char* before = s;
            c = pgx_i_utf8(&s);
            if (c == 0 || c == '\n' || c == ' ') {
                l.end = before;
                break;
            }

            l.width += advance(c, last);
            last = c;
        }

        const bool rest = c != 0 || l.end != word;
        if (wrap && rest && begin > 0 && l.width > max_w) {
            l.end = l.next = word;
            l.width = begin;
            return l;
        }

        if (c == '\n') {
            if (*s)
                l.next = s;
            else
                l.ends_line = true;
        }

        if (c != ' ')
            return l;

        l.width += font->xAdvance;
        l.spaces++;
        l.end = s;
        last = 0;
    }
}

/* This is not the width of the printed text: here a space is as wide as the font says, kerning begins anew with each
   word, and a new line at the end does not count. So does the original library. */
int pgx_string_get_bbox(const char* str, int* w, int* h, int max_w, uint32_t wrap) {
    int lines = 0, width = 0;
    if (w)
        *w = 0;
    if (h)
        *h = 0;
    if (!font) {
        pgx_i_error(PGX_ERR_NO_BOUND_FONT);
        return -1;
    }

    if (!str)
        return -1;
    if (max_w <= 0)
        max_w = NO_LIMIT;

    for (const char* s = str; *s; lines++) {
        int before = 0;
        for (;;) {
            const char* const word = s;
            const char* at = s;
            int c, last = 0, x = before;
            while (c = pgx_i_utf8(&s), c && c != '\n' && c != ' ') {
                x += advance(c, last);
                last = c;
                at = s;
            }

            if (wrap && before > 0 && x > max_w) {
                x = before;
                s = word;
                c = '\n';
            } else if (c == ' ') {
                x += font->xAdvance;
                before = x;
                if (*s)
                    continue;
            } else if (!c)
                s = at;

            width = pgx_i_max(width, x);
            break;
        }
    }

    if (w)
        *w = pgx_i_min(width, max_w);
    if (h)
        *h = lines * font->yAdvance;

    return lines;
}

/* Positions are added up in single precision and cut off at the end, since that decides on which pixel a letter of
   centred or justified text lands. */
void pgx_print_to_position(const char* str, int* pos_x, int* pos_y, int x, int y, int w, int h, uint32_t fg_col,
                           uint32_t align) {
    if (!font) {
        pgx_i_error(PGX_ERR_NO_BOUND_FONT);
        return;
    }

    int from_x = 0, from_y = 0;
    if (!pos_x)
        pos_x = &from_x;
    if (!pos_y)
        pos_y = &from_y;

    if (!str || *pos_y >= h)
        return;

    const bool wrap = (align & PGX_TEXT_WRAP) != 0;
    const uint32_t side = align & PGX_ALIGNX_MASK, height = align & PGX_ALIGNY_MASK;
    const text_box box = {x, y, x + w, y + h};
    const int dy = font->yAdvance, rise = y + font->max_ascender;
    int start = *pos_x;
    float line_step = (float)dy, line_y = (float)(rise + *pos_y);

    if (height) {
        int lines = 0;
        for (const char* s = *str ? str : 0; s; lines++)
            s = measure(s, 0, w, wrap).next;

        const int free_y = h - lines * dy;
        if (height == PGX_ALIGNY_BOTTOM)
            line_y += (float)free_y;
        else if (height == PGX_ALIGNY_CENTER)
            line_y += (float)free_y * 0.5f;
        else if (free_y > 0 && lines)
            line_step += (float)free_y / (float)lines;
    }

    if (!*str) {
        *pos_y = (int)line_y - rise;
        return;
    }

    begin(fg_col);
    for (const char* s = str; s;) {
        line l = wrap || side ? measure(s, start, w, wrap) : whole_line(s, start);
        const bool pushed = start != 0 && (wrap || side) && l.width > w;
        const bool below = pushed || l.next == s;
        l.width -= start;
        if (pushed) { /* the whole line goes below when it does not fit behind the start */
            l.end = l.next = s;
            l.width = l.spaces = 0;
        }

        const int free_x = w - l.width, baseline = (int)line_y;
        float px = (float)(x + start), stretch = 0;
        if (side == PGX_ALIGNX_RIGHT)
            px = (float)(x + free_x);
        else if (side == PGX_ALIGNX_CENTER)
            px = (float)x + (float)free_x * 0.5f;
        else if (side == PGX_ALIGNX_JUSTIFY) {
            px = (float)x;
            if (l.next == l.end && l.spaces)
                l.spaces--; /* the space at which the line was broken */
            if (l.spaces > 0 && free_x > 0)
                stretch = (float)free_x / (float)l.spaces;
        }

        int last = s > str ? s[-1] : 0; /* space or line feed */
        float before_space = 0;
        while (s < l.end && px < (float)box.x1) {
            const int c = pgx_i_utf8(&s);
            const int left_of = last;
            last = c;
            if (c == ' ') { /* as wide as the font says, even if it has a glyph for it */
                before_space = px;
                px += (float)font->xAdvance + stretch;
                continue;
            }

            const pgx_font_range_t* r;
            const pgx_glyph_t* g = find(c, &r);
            if (!g)
                continue; /* takes no space here, although the width includes it */

            const int a = kerned(g, left_of);
            if (g->width) {
                const int left = (int)(px + (float)(a - g->xAdvance)) + g->xOffset;
                draw(g->bitmapOffset, bitmap_end(r, g), g->width, left, baseline + g->yOffset, &box);
            }

            px += (float)a;
        }

        const float next_y = line_y + line_step;
        *pos_x = (int)px - x;
        *pos_y = baseline - rise;
        s = l.next;
        if (!s && !l.ends_line)
            return;
        if (baseline - y >= h && !below) { /* the position stays at the end of the last line that reaches the bottom */
            if (last == ' ' && l.end == s)
                *pos_x = (int)before_space - x;
            return;
        }

        start = 0;
        line_y = next_y;
        *pos_x = 0;
        *pos_y = (int)line_y - rise;
        if (*pos_y >= h)
            return;
    }
}

void pgx_print(const char* str, int x, int y, int w, int h, uint32_t fg_col, uint32_t align) {
    int px = 0, py = 0;
    pgx_print_to_position(str, &px, &py, x, y, w, h, fg_col, align);
}

/* ------------------------------------------------------------------ fonts whose glyphs have numbers */
static const pgx_glyph_indexed_t* indexed(int id) {
    const pgx_glyph_indexed_t* g = font->indexed_glyphs;
    if (!g)
        return 0;

    for (; g->id != id; g++)
        if (g[1].id < 0)
            return 0;

    return g;
}

static int draw_indexed(int id, int x, int y) {
    const pgx_glyph_indexed_t* g = indexed(id);
    if (!g)
        return 0;

    int end = g[1].bitmapOffset > g->bitmapOffset && g[1].bitmapOffset < font->bitmap_size ? g[1].bitmapOffset
                                                                                           : font->bitmap_size;
    if (g->width)
        draw((uint32_t)g->bitmapOffset, (uint32_t)end, g->width, x + g->xOffset, y + font->max_ascender + g->yOffset,
             0);

    return g->xAdvance;
}

void pgx_print_indexed(const int* ids, int id_count, int x, int y, uint32_t fg_col) {
    if (!font) {
        if (id_count <= 0)
            return;

        pgx_i_error(PGX_ERR_NO_BOUND_FONT);
        return;
    }

    begin(fg_col);
    for (int i = 0; i < id_count; i++)
        x += draw_indexed(ids[i], x, y);
}

void pgx_print_char_indexed(const int id, int x, int y, uint32_t fg_col) {
    pgx_print_indexed(&id, 1, x, y, fg_col);
}

void pgx_string_indexed_get_bbox(const int* ids, int id_count, int* w, int* h, int max_w) {
    if (!font) {
        pgx_i_error(PGX_ERR_NO_BOUND_FONT);
        return;
    }

    if (!ids)
        return;

    int width = 0;
    if (max_w <= 0)
        max_w = NO_LIMIT;
    for (int i = 0; i < id_count && width <= max_w; i++) {
        const pgx_glyph_indexed_t* g = indexed(ids[i]);
        width += g ? g->xOffset + g->xAdvance : 0;
    }

    *w = pgx_i_min(width, max_w);
    *h = font->yAdvance;
}

void pgx_string_indexed_size(const int* ids, int id_count, int* w, int* h) {
    if (!font) {
        pgx_i_error(PGX_ERR_NO_BOUND_FONT);
        return;
    }

    int width = 0;
    for (int i = 0; i < id_count; i++) {
        const pgx_glyph_indexed_t* g = indexed(ids[i]);
        width += g ? g->xAdvance : 0;
    }

    *w = width;
    *h = font->yAdvance;
}
