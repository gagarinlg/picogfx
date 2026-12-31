/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* Text with bitmap fonts. */
#if defined(__GNUC__) && !defined(__clang__)
/* whatever the project is built with; and no calls of memcpy() and memset(), which may be slow, in place of loops */
#pragma GCC optimize ("O3", "no-tree-loop-distribute-patterns", "align-functions=16")
#endif

#include "pgx_internal.h"
#include "pgx_font.h"

static PGX_THREAD_LOCAL pgx_font_t *font;

/* Next character of a UTF-8 string, 0 at the end. Invalid bytes are returned as they are, so Latin-1 text stays legible. */
int pgx_i_utf8(const char **s)
{
    const uint8_t *p = (const uint8_t *)*s;
    if (!*p) return 0;
    int n = *p >= 0xf0 && *p < 0xf8 ? 3 : *p >= 0xe0 && *p < 0xf0 ? 2 : *p >= 0xc2 && *p < 0xe0 ? 1 : 0, c = n ? *p & (0x3f >> n) : *p;
    for (int i = 1; i <= n; i++) {
        if ((p[i] & 0xc0) != 0x80) { *s += 1; return *p; }
        c = c << 6 | (p[i] & 0x3f);
    }
    *s += 1 + n;
    return c;
}

void pgx_bind_font(pgx_font_t *f)
{
    font = f;
    if (!f) { pgx_i_error(PGX_ERR_NO_BOUND_FONT); return; }
    if (!f->bo.base_virt && f->bitmap) {                        /* read the bitmaps where they are */
        f->bo.size = f->bitmap_size;
        f->bo.base_virt = (void *)(uintptr_t)f->bitmap;
        f->bo.base_phys = (uintptr_t)f->bitmap;
    }
}

int pgx_font_get_x_advance(void) { return font ? font->xAdvance : 0; }

/* ------------------------------------------------------------------ glyphs */
static const pgx_glyph_t *find(int c, const pgx_font_range_t **range)
{
    for (const pgx_font_range_t *r = font->ranges; r && r->glyphs; r++)
        if ((uint32_t)c >= r->first && (uint32_t)c <= r->last) { *range = r; return &r->glyphs[(uint32_t)c - r->first]; }
    return 0;
}

static int advance(int c, int last)
{
    const pgx_font_range_t *r;
    const pgx_glyph_t *g = find(c, &r);
    if (!g) return font->xAdvance;
    int x = g->xAdvance;
    if (font->kern_pairs)
        for (int i = 0; i < g->kern_length; i++)
            if (font->kern_pairs[g->kern_offset + (uint32_t)i].left == (uint32_t)last) x += font->kern_pairs[g->kern_offset + (uint32_t)i].x_offset;
    return x;
}

static void begin(uint32_t color)
{
    const uint32_t alpha = color >> 24;
    if (alpha == 255 || pgx_i.overdraw) {
        pgx_set_blend_blit(PGX_BL_SRC_OVER | PGX_BLOP_SRC_PREMULT);
        pgx_set_tex_color(color);
        return;
    }

    pgx_i_blend_letters();
    pgx_set_const_color(color);
    uint32_t scaled = color & 0xff000000u;
    for (int i = 0; i < 24; i += 8) scaled |= ((color >> i & 255u) * alpha + 127u) / 255u << i;
    pgx_set_tex_color(scaled);
}

static void draw(uint32_t offset, uint32_t end, int width, int x, int y)
{
    static const uint8_t formats[9] = { 0, PGX_A1, PGX_A2, 0, PGX_A4, 0, 0, 0, PGX_A8 };
    uint8_t format = font->bpp <= 8 ? formats[font->bpp] : 0;
    int stride = (width * font->bpp + 7) / 8;
    if (!format || stride <= 0 || end <= offset) return;
    int h = (int)(end - offset) / stride;
    pgx_bind_src_tex(font->bo.base_phys + offset, (uint32_t)width, (uint32_t)h, format, stride, PGX_FILTER_PS);
    pgx_blit(x, y);
}

/* The bitmap of a glyph ends where the next one begins. The last glyph of a range has no neighbour in the table. */
static uint32_t bitmap_end(const pgx_font_range_t *range, const pgx_glyph_t *g)
{
    uint32_t end = (uint32_t)font->bitmap_size;
    if (g != &range->glyphs[range->last - range->first]) return pgx_min2(g[1].bitmapOffset, end);
    for (const pgx_font_range_t *r = font->ranges; r->glyphs; r++) {
        uint32_t o = r->glyphs[0].bitmapOffset;
        if (o > g->bitmapOffset && o < end) end = o;
    }
    return end;
}

/* ------------------------------------------------------------------ lines */
typedef struct {
    const char *end, *next;             /* first character that is not drawn; beginning of the next line, 0 = none */
    int  width, spaces;                 /* without spaces at the end */
    bool wrapped;
} line;

static line measure(const char *s, int x, int max_w, bool wrap)
{
    line l = { s, 0, 0, 0, false }, at_space = l;
    int last = 0, spaces = 0;
    bool any = x > 0, have_space = false;
    for (;;) {
        const char *before = s;
        int c = pgx_i_utf8(&s);
        if (c == 0) return l;
        if (c == '\n') { l.next = s; return l; }
        if (c == '\r') continue;
        int a = advance(c, last);
        last = c;
        if (c == ' ') {
            if (l.end != at_space.end || !have_space) { at_space = l; have_space = true; }
            spaces++;
            x += a;
            continue;
        }
        if (wrap && x + a > max_w && any) {
            line r = have_space ? at_space : l;
            r.wrapped = true;
            r.next = have_space ? r.end : before;
            while (*r.next == ' ') r.next++;
            return r;
        }
        x += a;
        any = true;
        l.end = s;
        l.width = x;
        l.spaces = spaces;
    }
}

int pgx_string_get_bbox(const char *str, int *w, int *h, int max_w, uint32_t wrap)
{
    int lines = 0, width = 0;
    if (w) *w = 0;
    if (h) *h = 0;
    if (!font) { pgx_i_error(PGX_ERR_NO_BOUND_FONT); return 0; }
    if (!str) return 0;
    for (const char *s = str; s; ) {
        line l = measure(s, 0, max_w, wrap != 0);
        width = pgx_i_max(width, l.width);
        lines++;
        s = l.next;
    }
    if (w) *w = width;
    if (h) *h = lines * font->yAdvance;
    return lines;
}

void pgx_print_to_position(const char *str, int *pos_x, int *pos_y, int x, int y, int w, int h, uint32_t fg_col, uint32_t align)
{
    if (!font) { pgx_i_error(PGX_ERR_NO_BOUND_FONT); return; }
    if (!str || !*str) return;
    bool wrap = (align & PGX_TEXT_WRAP) != 0;
    int px = *pos_x, py = *pos_y, count = 1, number = 0, extra_y = 0, top = 0, dy = font->yAdvance;
    if (align & PGX_ALIGNY_MASK) {
        int sx = px;
        const char *s = str;
        for (count = 0; s; count++, sx = 0) s = measure(s, sx, w, wrap).next;
        int free_y = h - count * dy - py;
        switch (align & PGX_ALIGNY_MASK) {
        case PGX_ALIGNY_BOTTOM: top = free_y; break;
        case PGX_ALIGNY_CENTER: top = free_y / 2; break;
        default: extra_y = free_y > 0 ? free_y : 0; break;
        }
    }
    begin(fg_col);
    int start_y = py;
    for (const char *s = str; s; number++) {
        line l = measure(s, px, w, wrap);
        int line_y = start_y + top + number * dy + (count > 1 ? extra_y * number / (count - 1) : 0);
        int free_x = w - l.width, last = 0, space = 0;
        if (px == 0) switch (align & PGX_ALIGNX_MASK) {
        case PGX_ALIGNX_RIGHT:   px = free_x; break;
        case PGX_ALIGNX_CENTER:  px = free_x / 2; break;
        case PGX_ALIGNX_JUSTIFY: if (l.wrapped && free_x < 0) free_x = 0; break;
        default: break;
        }
        bool stretch = (align & PGX_ALIGNX_MASK) == PGX_ALIGNX_JUSTIFY && l.wrapped && l.spaces > 0;
        int shift = 0;
        if (line_y >= h && !(align & PGX_ALIGNY_MASK)) { *pos_x = px; *pos_y = line_y; return; }
        while (s < l.end) {
            int c = pgx_i_utf8(&s);
            if (c == '\r') continue;
            const pgx_font_range_t *r;
            const pgx_glyph_t *g = find(c, &r);
            int a = advance(c, last), kern = g ? a - g->xAdvance : 0;
            if (g && g->width && px + shift < w)
                draw(g->bitmapOffset, bitmap_end(r, g), g->width, x + px + shift + kern + g->xOffset, y + line_y + font->max_ascender + g->yOffset);
            if (c == ' ' && stretch) { space++; shift = free_x * space / l.spaces; }
            px += a;
            last = c;
        }
        *pos_x = px + shift;
        *pos_y = line_y;
        px = 0;
        s = l.next;
    }
}

void pgx_print(const char *str, int x, int y, int w, int h, uint32_t fg_col, uint32_t align)
{
    int px = 0, py = 0;
    pgx_print_to_position(str, &px, &py, x, y, w, h, fg_col, align);
}

/* ------------------------------------------------------------------ fonts whose glyphs have numbers */
static const pgx_glyph_indexed_t *indexed(int id)
{
    const pgx_glyph_indexed_t *g = font->indexed_glyphs;
    if (!g) return 0;
    for (int i = 0; i < 65536 && g[i].bitmapOffset >= 0 && g[i].bitmapOffset < font->bitmap_size; i++) if (g[i].id == id) return &g[i];
    return 0;
}

static int draw_indexed(int id, int x, int y)
{
    const pgx_glyph_indexed_t *g = indexed(id);
    if (!g) return font->xAdvance;
    int end = g[1].bitmapOffset > g->bitmapOffset && g[1].bitmapOffset < font->bitmap_size ? g[1].bitmapOffset : font->bitmap_size;
    if (g->width) draw((uint32_t)g->bitmapOffset, (uint32_t)end, g->width, x + g->xOffset, y + font->max_ascender + g->yOffset);
    return g->xAdvance;
}

void pgx_print_indexed(const int *ids, int id_count, int x, int y, uint32_t fg_col)
{
    if (!font) { pgx_i_error(PGX_ERR_NO_BOUND_FONT); return; }
    begin(fg_col);
    for (int i = 0; i < id_count; i++) x += draw_indexed(ids[i], x, y);
}
void pgx_print_char_indexed(const int id, int x, int y, uint32_t fg_col) { pgx_print_indexed(&id, 1, x, y, fg_col); }

void pgx_string_indexed_get_bbox(const int *ids, int id_count, int *w, int *h, int max_w)
{
    int width = 0;
    if (!font) { pgx_i_error(PGX_ERR_NO_BOUND_FONT); return; }
    for (int i = 0; i < id_count; i++) { const pgx_glyph_indexed_t *g = indexed(ids[i]); width += g ? g->xAdvance : font->xAdvance; }
    *w = max_w > 0 && width > max_w ? max_w : width;
    *h = font->yAdvance;
}
