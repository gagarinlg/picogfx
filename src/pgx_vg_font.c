/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* Text from outlines. */
#if defined(__GNUC__) && !defined(__clang__)
/* whatever the project is built with; and no calls of memcpy() and memset(), which may be slow, in place of loops */
#pragma GCC optimize("O3", "no-tree-loop-distribute-patterns", "align-functions=16", "fp-contract=off")
#endif
/* Joined operations (fp-contract) round differently from the original library, and the last bits of a corner decide
   about pixels. */

#include "pgx_vg_internal.h"

#define PIXEL_PER_POINT (96.0f / 72.0f)

static bool ready(void) {
    if (pgx_v.font)
        return true;

    pgx_v_error(PGX_VG_ERR_NO_BOUND_FONT);
    return false;
}

static float scale_for(const pgx_vg_font_t* f, float points) {
    return points * PIXEL_PER_POINT / (float)(f->version >= 2 && f->units_per_em ? f->units_per_em : 1000);
}

void pgx_vg_bind_font(pgx_vg_font_t* f) {
    if (!f) {
        pgx_v_error(PGX_VG_ERR_NO_BOUND_FONT);
        return;
    }

    if (f->version == 1)
        pgx_v_error(PGX_VG_ERR_DEPRECATED_FONT);
    else if (f->version != PGX_VG_FONT_VERSION) {
        pgx_v_error(PGX_VG_ERR_UNSUPPORTED_FONT);
        return;
    }

    pgx_v.font = f;
    pgx_v.font_scale = pgx_v.font_size > 0 ? scale_for(f, pgx_v.font_size) : 1;
}

void pgx_vg_set_font_size(float size) {
    if (!(size > 0)) {
        pgx_v_error(PGX_VG_ERR_INVALID_ARGUMENTS);
        return;
    }

    pgx_v.font_size = size;
    if (ready())
        pgx_v.font_scale = scale_for(pgx_v.font, size);
}

int pgx_vg_get_ascender_pt(void) {
    return ready() ? (int)(pgx_v.font->ascender * pgx_v.font_scale) : 0;
}

/* ------------------------------------------------------------------ characters, in font units */
static const pgx_vg_glyph_t* find(int c) {
    for (const pgx_vg_font_range_t* r = pgx_v.font->ranges; r && r->glyphs; r++)
        if ((uint32_t)c >= r->first && (uint32_t)c <= r->last)
            return &r->glyphs[(uint32_t)c - r->first];
    return 0;
}

static float kerning(const pgx_vg_glyph_t* g, int last) {
    const pgx_vg_kern_pair_t* k = pgx_v.font->kern_pairs;
    if (k && last)
        for (int i = 0; i < g->kern_length; i++)
            if (k[g->kern_offset + (uint32_t)i].left == (uint32_t)last)
                return k[g->kern_offset + (uint32_t)i].x_offset;
    return 0;
}

static float advance(int c, int last) {
    const pgx_vg_glyph_t* g = find(c);
    return g ? g->xAdvance + kerning(g, last) : pgx_v.font->xAdvance;
}

static pgx_v_shape shape(const pgx_vg_glyph_t* g, float k, float x, float y) {
    return (pgx_v_shape){pgx_v.font->segment + g->segment_offset,
                         g->segment_length,
                         pgx_v.font->data + g->data_offset,
                         g->data_length,
                         k,
                         -k,
                         x,
                         y};
}

/* box of a glyph whose origin is at x, y; false = nothing to draw */
static bool glyph_box(const pgx_vg_glyph_t* g, float k, float x, float y, float b[4]) {
    if (!g || !g->segment_length)
        return false;
    if (g->bbox_xmax > g->bbox_xmin && g->bbox_ymax > g->bbox_ymin) {
        b[0] = x + k * (float)g->bbox_xmin;
        b[1] = y - k * (float)g->bbox_ymax;
        b[2] = x + k * (float)g->bbox_xmax;
        b[3] = y - k * (float)g->bbox_ymin;
        return true;
    }

    pgx_v_shape s = shape(g, k, x, y);

    return pgx_v_bounds(&s, b) && b[0] <= b[2];
}

/* ------------------------------------------------------------------ lines. All lengths in pixels before the matrix */
typedef struct line_s {
    const char *end, *next; /* behind its last character, spaces included; the next line or 0 */
    float width;            /* with these spaces */
    int gaps;               /* parts of the free space when it is justified */
} line_t;

/* A line ends before the first word that does not fit. Where several spaces follow each other there are empty words
   between them. The first word is never too long. Like in the original library, a character that the font does not have
   counts here with the width of the font. */
static line_t measure(const char* s, float max_w, bool wrap) {
    line_t l = {s, 0, 0, *s == ' '};
    int last = 0;
    float x = 0;

    for (bool first = true;; first = false) {
        int c;
        float word = 0; /* on its own, so that the sum rounds like in the original library */
        while (c = pgx_i_utf8(&s), c && c != '\n' && c != ' ') {
            word += advance(c, last) * pgx_v.font_scale;
            last = c;
        }

        x += word;

        if (wrap && !first && x > max_w) {
            l.next = *l.end ? l.end : 0;
            l.gaps--;
            return l;
        }

        l.width = x;
        l.end = s;
        if (c != ' ') {
            l.end = c ? s - 1 : s;
            l.next = c && *s ? s : 0;
            return l;
        }

        x += advance(c, last) * pgx_v.font_scale;
        last = c;
        l.width = x;
        l.gaps++;
    }
}

int pgx_vg_string_get_bbox(const char* str, float* w, float* h, float max_w, uint32_t wrap) {
    int lines = 0;
    float width = 0;
    if (w)
        *w = 0;
    if (h)
        *h = 0;
    if (!ready() || !str)
        return 0;

    for (const char* s = str; s; lines++) {
        const line_t l = measure(s, max_w, wrap != 0);
        width = pgx_i_maxf(width, l.width);
        s = l.next;
    }

    if (w)
        *w = width;
    if (h)
        *h = (float)lines * pgx_v.font->size * pgx_v.font_scale;

    return lines;
}

/* A letter in the units of the font and the matrix that brings it to its place */
typedef struct letter_s {
    pgx_v_shape shape;
    float box[4];
    float m[9];
} letter_t;

/* next character, its position, the character before */
typedef struct cursor_s {
    const char* s;
    float x;
    int last;
} cursor_t;

static void place_letter(letter_t* l, const float* m, float k, float x, float y) {
    for (int i = 0; i < 9; i += 3) {
        l->m[i] = m[i] * k;
        l->m[i + 1] = -m[i + 1] * k;
        l->m[i + 2] = m[i] * x + m[i + 1] * y + m[i + 2];
    }
}

/* The next letter that has an outline. Characters that the font does not have take no room here, except a space. */
static const pgx_vg_glyph_t* next_glyph(cursor_t* at, const char* end, float space, float* x) {
    const float k = pgx_v.font_scale;

    while (at->s < end) {
        const int c = pgx_i_utf8(&at->s);
        const pgx_vg_glyph_t* g = find(c);
        const float kern = g ? kerning(g, at->last) * k : 0;
        *x = at->x + kern;
        float width = g ? (g->xAdvance + kerning(g, at->last)) * k : c == ' ' ? pgx_v.font->xAdvance * k : 0;
        if (c == ' ')
            width += space;
        at->x += width;
        at->last = c;
        if (g && g->segment_length)
            return g;
    }

    return 0;
}

/* Neighbours share the stencil as long as the smooth edges of both do not touch the same pixels, where they would be
   mixed twice, and as long as the gap between them has few pixels. */
static void draw_line(const line_t* l, const char* s, float x, float y, float space, float limit, const float* m,
                      const pgx_v_paint* q) {
    enum gap_e {
        GAP = 500
    }; /* pixels that take as long as painting another part */

    const float k = pgx_v.font_scale, height = pgx_v.font->size * k, area = fabsf(m[0] * m[4] - m[1] * m[3]);
    const float widest = area * height > 1e-6f ? GAP / (area * height) : 1e30f;
    const float narrowest = area > 1e-6f ? 1.5f * pgx_i_sqrt(m[1] * m[1] + m[4] * m[4]) / area : 1e30f;
    const bool lines = pgx_v.rule == PGX_VG_STROKE;
    const bool single = lines || (q->locked && q->type != PGX_VG_PAINT_COLOR); /* the paint moves with every letter */

    cursor_t at = {s, x, 0};
    const pgx_vg_glyph_t* g = next_glyph(&at, l->end, space, &x);
    while (g && x < limit) {
        cursor_t from = at;
        const pgx_vg_glyph_t* first = g;
        const float start = x;
        float box[4], b[4];
        int count = 0;

        /* which letters can be painted together? */
        for (; g && x < limit; g = next_glyph(&at, l->end, space, &x)) {
            if (!glyph_box(g, k, x, y, b))
                continue;
            if (!count) {
                for (int i = 0; i < 4; i++)
                    box[i] = b[i];
            } else {
                if (single || b[0] - box[2] < narrowest || b[0] - box[2] > widest)
                    break;

                box[1] = pgx_i_minf(box[1], b[1]);
                box[2] = b[2];
                box[3] = pgx_i_maxf(box[3], b[3]);
            }

            count++;
        }

        if (!count)
            break;

        letter_t one;
        float at_x = start;
        const bool open = !lines && pgx_v_begin(box, m, 0, q, pgx_v.rule);
        for (const pgx_vg_glyph_t* n = first; count && (open || lines); n = next_glyph(&from, l->end, space, &at_x)) {
            if (!glyph_box(n, 1, 0, 0, b))
                continue;

            count--;
            one.box[0] = b[0];
            one.box[1] = -b[3]; /* y points upwards in the font */
            one.box[2] = b[2];
            one.box[3] = -b[1];
            place_letter(&one, m, k, at_x, y);
            one.shape = shape(n, 1, 0, 0);
            one.shape.sy = 1;
            if (lines) {
                /* The corners of letters are never round in the original library, and pointed only with the vector
                   unit. */
                const uint8_t join = pgx_v.join;
                if (join != PGX_VG_JOIN_MITER || !pgx_i_dev.vg)
                    pgx_v.join = PGX_VG_JOIN_BEVEL;
                pgx_v.lettering = true;
                pgx_v_draw(&one.shape, one.box, one.m, q, PGX_VG_STROKE);
                pgx_v.lettering = false;
                pgx_v.join = join;
            } else {
                pgx_v_aim(one.box, one.m);
                pgx_v_add_fill(&one.shape, one.m);
            }
        }

        if (open)
            pgx_v_end(pgx_v.rule, q, single ? one.m : m, 1);
    }

    if (pgx_i.cl && pgx_i.cl->flags & PGX_CL_FULL)
        pgx_v.error |= PGX_VG_ERR_CL_FULL;
}

void pgx_v_text(const pgx_v_paint* q, const char* str, float x, float y, const float* m) {
    if (!ready() || !str)
        return;

    const line_t l = measure(str, 0, false);
    draw_line(&l, str, x, y, 0, 1e30f, m, q);
}

void pgx_vg_print(PGX_VG_PAINT_HANDLE paint, const char* str, float x, float y, float w, float h, uint32_t align,
                  pgx_matrix3x3_t m) {
    enum leading_e {
        LEADING = 2
    }; /* 1 / pixels between two lines; does not count for the height of the text */

    float t[9];
    if (!paint) {
        pgx_v_error(PGX_VG_ERR_BAD_HANDLE);
        return;
    }

    if (!ready() || !str || !*str)
        return;

    pgx_v_total(m ? &m[0][0] : 0, t);
    const bool wrap = (align & PGX_VG_TEXT_WRAP) != 0;
    const float height = pgx_v.font->size * pgx_v.font_scale;
    float step = height + 1.0f / LEADING, base = y + pgx_v.font->ascender * pgx_v.font_scale;
    if (align & PGX_VG_ALIGNY_MASK) {
        int count = 0;
        for (const char* s = str; s; count++)
            s = measure(s, w, wrap).next;

        const float rest = h - (float)count * height;
        switch (align & PGX_VG_ALIGNY_MASK) {
        case PGX_VG_ALIGNY_BOTTOM:
            base += rest;
            break;
        case PGX_VG_ALIGNY_CENTER:
            base += 0.5f * rest;
            break;
        default:
            step += pgx_i_maxf(0, rest) / (float)count;
            break;
        }
    }

    const char* s = str;
    for (; s && base < y + h; base += step) {
        const line_t l = measure(s, w, wrap);
        const float rest = w - l.width;
        float left = x, space = 0;
        switch (align & PGX_VG_ALIGNX_MASK) {
        case PGX_VG_ALIGNX_RIGHT:
            left = x + w - l.width;
            break;
        case PGX_VG_ALIGNX_CENTER:
            left += 0.5f * rest;
            break;
        case PGX_VG_ALIGNX_JUSTIFY:
            if (l.gaps > 0 && rest > 0)
                space = rest / (float)l.gaps;
            break;
        default:
            break;
        }

        draw_line(&l, s, left, base, space, x + w, t, paint);
        s = l.next;
    }
}

float pgx_vg_print_char(PGX_VG_PAINT_HANDLE paint, char ch, float x, float y, pgx_matrix3x3_t m, uint32_t orientation) {
    if (!paint) {
        pgx_v_error(PGX_VG_ERR_BAD_HANDLE);
        return 0;
    }

    if (!ready())
        return 0;

    const char s[2] = {ch, 0};
    const float a = advance((uint8_t)ch, 0) * pgx_v.font_scale;
    const line_t l = {s + 1, 0, a, 0};
    float t[9];
    pgx_v_total(m ? &m[0][0] : 0, t);
    if (orientation & PGX_VG_CHAR_RTL)
        x -= a;
    if (orientation & PGX_VG_CHAR_BTT)
        y -= pgx_v.font->size * pgx_v.font_scale;
    if (ch)
        draw_line(&l, s, x, y, 0, 1e30f, t, paint);

    return a;
}

/* ------------------------------------------------------------------ bitmap font */
static bool small(int v, int low, int high) {
    return v >= low && v <= high;
}

pgx_font_t* pgx_vg_generate_raster_font(int size, int pool) {
    if (!ready())
        return 0;
    if (size <= 0) {
        pgx_v_error(PGX_VG_ERR_INVALID_ARGUMENTS);
        return 0;
    }

    if (!pgx_v.ready) {
        pgx_v_error(PGX_VG_ERR_NO_INIT);
        return 0;
    }

    if (!pgx_i.cl) {
        pgx_v_error(PGX_VG_ERR_NO_BOUND_CL);
        return 0;
    }

    const pgx_vg_font_t* f = pgx_v.font;
    float k = scale_for(f, (float)size), b[4];
    size_t glyphs = 0, ranges = 0, kerns = 0;
    for (const pgx_vg_font_range_t* r = f->ranges; r && r->glyphs; r++) {
        ranges++;
        for (uint32_t i = 0; i <= r->last - r->first; i++, glyphs++)
            if (f->kern_pairs && r->glyphs[i].kern_length
                && r->glyphs[i].kern_offset + r->glyphs[i].kern_length > kerns)
                kerns = r->glyphs[i].kern_offset + r->glyphs[i].kern_length;
    }

    int ascender = pgx_i_round(f->ascender * k), line_height = pgx_i_round(f->size * k),
        missing = pgx_i_round(f->xAdvance * k);
    if (!glyphs || !small(ascender, 0, 255) || !small(line_height, 0, 255) || !small(missing, 0, 255)) {
        pgx_v_error(PGX_VG_ERR_INVALID_ARGUMENTS);
        return 0;
    }

    pgx_font_t* n = pgx_i_alloc(sizeof *n + (ranges + 1) * sizeof(pgx_font_range_t) + (glyphs + 1) * sizeof(pgx_glyph_t)
                                + kerns * sizeof(pgx_kern_pair_t));
    if (!n)
        return 0;

    pgx_font_range_t* nr = (pgx_font_range_t*)(void*)(n + 1);
    pgx_glyph_t* ng = (pgx_glyph_t*)(void*)(nr + ranges + 1);
    pgx_kern_pair_t* nk = (pgx_kern_pair_t*)(void*)(ng + glyphs + 1);
    uint32_t bytes = 0;
    pgx_glyph_t* o = ng;
    for (const pgx_vg_font_range_t* r = f->ranges; r && r->glyphs; r++, nr++) {
        nr->first = r->first;
        nr->last = r->last;
        nr->glyphs = o;
        for (uint32_t i = 0; i <= r->last - r->first; i++, o++) {
            const pgx_vg_glyph_t* g = &r->glyphs[i];
            int x0 = 0, y0 = 0, w = 0, h = 0, a = pgx_i_round(g->xAdvance * k);
            if (glyph_box(g, k, 0, 0, b)) {
                x0 = pgx_i_floor(b[0]);
                y0 = pgx_i_floor(b[1]);
                w = pgx_i_ceil(b[2]) - x0;
                h = pgx_i_ceil(b[3]) - y0;
            }

            if (!small(x0, -128, 127) || !small(y0, -128, 127) || !small(w, 0, pgx_i_min(255, pgx_v.w)) || h > pgx_v.h
                || !small(a, 0, 255)) {
                pgx_v_error(PGX_VG_ERR_INVALID_ARGUMENTS);
                pgx_host_free(n);
                return 0;
            }

            o->bitmapOffset = bytes;
            o->width = (uint8_t)w;
            o->xAdvance = (uint8_t)a;
            o->xOffset = (int8_t)x0;
            o->yOffset = (int8_t)y0;
            if (f->kern_pairs) {
                o->kern_offset = g->kern_offset;
                o->kern_length = g->kern_length;
            }

            bytes += (uint32_t)(w * h);
        }
    }

    for (size_t i = 0; i < kerns; i++) {
        nk[i].left = f->kern_pairs[i].left;
        nk[i].x_offset = (int8_t)pgx_i_min(127, pgx_i_max(-128, pgx_i_round(f->kern_pairs[i].x_offset * k)));
    }

    pgx_buffer_t bo = pgx_buffer_create_pool(pool, (int)bytes + 4);
    void* p = bo.base_virt ? pgx_buffer_map(&bo) : 0;
    if (!p) {
        pgx_v_error(PGX_VG_ERR_BAD_BUFFER);
        pgx_host_free(n);
        return 0;
    }

    memset(p, 0, bytes + 4);
    pgx_buffer_flush(&bo);
    pgx_buffer_unmap(&bo);
    const pgx_font_t whole = {.bo = bo,
                              .ranges = (const pgx_font_range_t*)(void*)(n + 1),
                              .bitmap_size = (int)bytes,
                              .bitmap = bo.base_virt,
                              .xAdvance = (uint8_t)missing,
                              .yAdvance = (uint8_t)line_height,
                              .max_ascender = (uint8_t)ascender,
                              .bpp = 8,
                              .kern_pairs = kerns ? nk : 0};
    pgx_i_copy(n, &whole, sizeof whole);

    /* the glyphs, each with its bitmap as target */
    pgx_i_tex target = pgx_i.tex[0];
    int clip[4];
    const bool masking = pgx_v.masking;
    const uint32_t blend = pgx_v.blend;
    pgx_i_copy(clip, pgx_i.clip, sizeof clip);
    pgx_v.masking = false;
    pgx_v.blend = PGX_BL_SRC_OVER | PGX_BLOP_SRC_PREMULT;
    pgx_v_paint q;
    pgx_v_paint_init(&q);
    q.color = 0xffffffffu;
    static const float one[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    o = ng;
    for (const pgx_vg_font_range_t* r = f->ranges; r && r->glyphs; r++)
        for (uint32_t i = 0; i <= r->last - r->first; i++, o++) {
            if (!o->width)
                continue;

            int h =
                (int)(o[1].width || o[1].bitmapOffset ? o[1].bitmapOffset - o->bitmapOffset : bytes - o->bitmapOffset)
                / o->width;
            if (h <= 0)
                continue;

            const pgx_v_shape s = shape(&r->glyphs[i], k, -(float)o->xOffset, -(float)o->yOffset);
            const float box[4] = {0, 0, o->width, (float)h};
            pgx_i.tex[0] = (pgx_i_tex){(uint32_t)bo.base_phys + o->bitmapOffset, PGX_L8, 0, o->width, h, o->width};
            pgx_i.clip[0] = pgx_i.clip[1] = 0;
            pgx_i.clip[2] = o->width;
            pgx_i.clip[3] = h;
            pgx_i.lost |= PGX_LOST_TEX(0) | PGX_LOST_CLIP;
            if (pgx_v_begin(box, one, 0, &q, PGX_VG_FILL_NON_ZERO)) {
                pgx_v_add_fill(&s, one);
                pgx_v_end(PGX_VG_FILL_NON_ZERO, &q, one, 1);
            }
        }
    pgx_v.masking = masking;
    pgx_v.blend = blend;
    pgx_i.tex[0] = target;
    pgx_i_copy(pgx_i.clip, clip, sizeof clip);
    pgx_i.lost |= PGX_LOST_TEX(0) | PGX_LOST_CLIP;
    if (pgx_i.cl->flags & PGX_CL_FULL) {
        pgx_v_error(PGX_VG_ERR_CL_FULL); /* the GPU never gets this list, so it does not need the bitmaps */
        pgx_vg_destroy_raster_font(n);
        return 0;
    }

    return n;
}

void pgx_vg_destroy_raster_font(pgx_font_t* n) {
    if (!n)
        return;

    pgx_buffer_destroy(&n->bo);
    pgx_host_free(n);
}
