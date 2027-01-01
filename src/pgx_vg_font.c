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
    const uint32_t code = PGX_I_CODE(c);

    for (const pgx_vg_font_range_t* r = pgx_v.font->ranges; r && r->glyphs; r++)
        if (code >= r->first && code <= r->last)
            return &r->glyphs[code - r->first];
    return 0;
}

static const pgx_vg_kern_pair_t* pair(const pgx_vg_glyph_t* g, int last) {
    const pgx_vg_kern_pair_t* k = pgx_v.font->kern_pairs;
    if (k && last)
        for (int i = 0; i < g->kern_length; i++)
            if (k[g->kern_offset + (uint32_t)i].left == PGX_I_CODE(last))
                return &k[g->kern_offset + (uint32_t)i];
    return 0;
}

/* Kerning takes half a pixel more than the font says, as in the original library. */
static float kerning(const pgx_vg_kern_pair_t* p) {
    return pgx_v.font_scale * p->x_offset - 0.5f;
}

/* width of a text with one more character; kerning is added on its own, so that the sum rounds like in the original */
static float add_width(float x, int c, int last) {
    const pgx_vg_glyph_t* g = find(c);
    if (!g)
        return x + pgx_v.font_scale * pgx_v.font->xAdvance;

    x += pgx_v.font_scale * g->xAdvance;
    const pgx_vg_kern_pair_t* p = pair(g, last);

    return p ? x + kerning(p) : x;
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

/* Box of a glyph whose origin is at x, y; false = nothing to draw. It is the one in the font even if that one is empty,
   as in the original library: then of a filled letter only the pixels at its origin are drawn. */
static bool glyph_box(const pgx_vg_glyph_t* g, float k, float x, float y, float b[4]) {
    if (!g || !g->segment_length)
        return false;

    b[0] = x + k * (float)g->bbox_xmin;
    b[1] = y - k * (float)g->bbox_ymax;
    b[2] = x + k * (float)g->bbox_xmax;
    b[3] = y - k * (float)g->bbox_ymin;

    return true;
}

/* ------------------------------------------------------------------ lines. All lengths in pixels before the matrix */
typedef struct line_s {
    const char *end, *next; /* behind its last character, spaces included; the next line or 0 */
    float width;            /* with these spaces */
    int gaps;               /* parts of the free space when it is justified */
    bool character;         /* from pgx_vg_print_char(), which draws lines like those of any path */
} line_t;

/* A line ends before the first word that does not fit. Where several spaces follow each other there are empty words
   between them. The first word is never too long, nor is
   one behind spaces without width. Like in the original library, a character that the font does not have
   counts here with the width of the font. */
static line_t measure(const char* s, float max_w, bool wrap) {
    line_t l = {s, 0, 0, *s == ' ', false};
    float x = 0;

    for (;;) {
        int c, last = 0;
        float word = 0; /* on its own, so that the sum rounds like in the original library */
        while (c = pgx_i_utf8(&s), c && c != '\n' && c != ' ') {
            word = add_width(word, c, last);
            last = c;
        }

        const float before = x;
        x += word;

        if (wrap && before > 0 && x > max_w) {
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

        x += pgx_v.font->xAdvance * pgx_v.font_scale; /* even if the font has a glyph for it */
        l.width = x;
        l.gaps++;
    }
}

/* Like pgx_string_get_bbox() this is not the width of the printed text. Kerning takes half a pixel more. */
int pgx_vg_string_get_bbox(const char* str, float* w, float* h, float max_w, uint32_t wrap) {
    int lines = 0;
    float width = 0;
    if (w)
        *w = 0;
    if (h)
        *h = 0;
    if (!ready() || !str)
        return -1;

    const pgx_vg_font_t* f = pgx_v.font;
    const float k = pgx_v.font_scale;
    if (!(max_w > 0))
        max_w = 2147483648.0f;

    for (const char* s = str; *s; lines++) {
        float before = 0;
        for (;;) {
            const char* const word = s;
            const char* at = s;
            int c, last = 0;
            float x = 0; /* on its own, so that the sum rounds like in the original library */
            while (c = pgx_i_utf8(&s), c && c != '\n' && c != ' ') {
                x = add_width(x, c, last);
                last = c;
                at = s;
            }

            x += before;
            if (wrap && before > 0 && x > max_w) {
                x = before;
                s = word;
            } else if (c == ' ') {
                x += f->xAdvance * k;
                before = x;
                if (*s)
                    continue;
            } else if (!c)
                s = at;

            width = pgx_i_maxf(width, x);
            break;
        }
    }

    if (w)
        *w = pgx_i_minf(width, max_w);
    if (h)
        *h = f->size * k * (float)lines;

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
static const pgx_vg_glyph_t* next_glyph(cursor_t* at, const char* end, float space, float limit, float* x) {
    const float k = pgx_v.font_scale;

    while (at->s < end && at->x < limit) {
        const int c = pgx_i_utf8(&at->s), last = at->last;
        at->last = c;
        if (c == ' ') {
            at->x += space;
            continue;
        }

        const pgx_vg_glyph_t* g = find(c);
        if (!g)
            continue;

        const pgx_vg_kern_pair_t* p = pair(g, last);
        if (p)
            at->x += kerning(p);
        *x = at->x;
        at->x += g->xAdvance * k;
        if (g->segment_length)
            return g;
    }

    return 0;
}

/* Neighbours share the stencil as long as the smooth edges of both do not touch the same pixels, where they would be
   mixed twice, and as long as the gap between them has few pixels. */
static void draw_line(const line_t* l, const char* s, int before, float x, float y, float space, float limit,
                      const float* m, const pgx_v_paint* q) {
    enum gap_e {
        GAP = 500
    }; /* pixels that take as long as painting another part */

    const float k = pgx_v.font_scale, height = pgx_v.font->size * k, area = fabsf(m[0] * m[4] - m[1] * m[3]);
    const float widest = area * height > 1e-6f ? GAP / (area * height) : 1e30f;
    const float narrowest = area > 1e-6f ? 1.5f * pgx_i_sqrt(m[1] * m[1] + m[4] * m[4]) / area : 1e30f;
    const bool lines = pgx_v.rule == PGX_VG_STROKE;
    /* letters that are nearly flat are painted in a box of their own */
    const float units[6] = {m[0] * k, m[1] * k, 0, m[3] * k, m[4] * k, 0};
    const bool flat = !lines && !(m[6] != 0 || m[7] != 0) && pgx_v_box_misses(units);
    const bool single =
        lines || flat || (q->locked && q->type != PGX_VG_PAINT_COLOR); /* the paint moves with every letter */

    cursor_t at = {s, x, before};
    const pgx_vg_glyph_t* g = next_glyph(&at, l->end, space, limit, &x);
    while (g && x < limit) {
        cursor_t from = at;
        const pgx_vg_glyph_t* first = g;
        const float start = x;
        float box[4], b[4];
        int count = 0;
        bool empty = false; /* such a letter is painted alone */

        /* which letters can be painted together? */
        for (; g && x < limit; g = next_glyph(&at, l->end, space, limit, &x)) {
            if (!glyph_box(g, k, x, y, b))
                continue;
            if (!count) {
                for (int i = 0; i < 4; i++)
                    box[i] = b[i];
                empty = g->bbox_xmin == g->bbox_xmax;
            } else {
                if (single || empty || g->bbox_xmin == g->bbox_xmax || b[0] - box[2] < narrowest
                    || b[0] - box[2] > widest)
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
        const bool open = !lines && !flat && pgx_v_begin(box, m, 0, q, pgx_v.rule);
        for (const pgx_vg_glyph_t* n = first; count && (open || lines || flat);
             n = next_glyph(&from, l->end, space, limit, &at_x)) {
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
                if (!l->character && (join != PGX_VG_JOIN_MITER || !pgx_i_dev.vg))
                    pgx_v.join = PGX_VG_JOIN_BEVEL;
                pgx_v.lettering = !l->character;
                pgx_v_draw(&one.shape, one.box, one.m, q, PGX_VG_STROKE);
                pgx_v.lettering = false;
                pgx_v.join = join;
            } else if (flat) {
                pgx_v.lettering = true;
                pgx_v_draw(&one.shape, one.box, one.m, q, pgx_v.rule);
                pgx_v.lettering = false;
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
    draw_line(&l, str, 0, x, y, pgx_v.font->xAdvance * pgx_v.font_scale, 1e30f, m, q);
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
        const float blank = pgx_v.font->xAdvance * pgx_v.font_scale;
        float left = x, space = blank;
        switch (align & PGX_VG_ALIGNX_MASK) {
        case PGX_VG_ALIGNX_RIGHT:
            left = x + w - l.width;
            break;
        case PGX_VG_ALIGNX_CENTER:
            left += 0.5f * rest;
            break;
        case PGX_VG_ALIGNX_JUSTIFY:
            if (l.gaps > 0 && rest > 0)
                space = pgx_i_maxf(blank, rest / (float)l.gaps + blank);
            break;
        default:
            break;
        }

        draw_line(&l, s, s > str ? s[-1] : 0, left, base, space, x + w, t, paint);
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

    /* in two bytes, as a byte above 127 would not stand for itself */
    const char s[3] = {(char)(0xc0 | (uint8_t)ch >> 6), (char)(0x80 | (ch & 0x3f)), 0};
    const float a = ch == ' ' ? pgx_v.font->xAdvance * pgx_v.font_scale : add_width(0, (uint8_t)ch, 0);
    const line_t l = {s + 2, 0, a, 0, true};
    float t[9];
    pgx_v_total(m ? &m[0][0] : 0, t);
    if (orientation & PGX_VG_CHAR_RTL)
        x -= a;
    if (orientation & PGX_VG_CHAR_BTT)
        y -= pgx_v.font->size * pgx_v.font_scale;
    if (ch && ch != ' ')
        draw_line(&l, s, 0, x, y, 0, 1e30f, t, paint);

    return a;
}

/* ------------------------------------------------------------------ bitmap font */
static bool small(int v, int low, int high) {
    return v >= low && v <= high;
}

/* The bitmaps are laid out like those of the original library: each is as high as a line, with a column of room at both
   sides. The original never returns if all bitmaps together have less than 8192 bytes. */
static pgx_font_t* raster_font(int size, int pool, pgx_tex_format_t format) {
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
    const float k = scale_for(f, (float)size);
    const int height = ((int)(f->size * k + 0.5f) + 3) & ~3, missing = (int)(f->xAdvance * k);
    size_t glyphs = 0, ranges = 0, kerns = 0;
    uint32_t columns = 0;
    for (const pgx_vg_font_range_t* r = f->ranges; r && r->glyphs; r++) {
        ranges++;
        for (uint32_t i = 0; i <= r->last - r->first; i++, glyphs++) {
            const pgx_vg_glyph_t* g = &r->glyphs[i];
            const int width = (int)((float)(g->bbox_xmax - g->bbox_xmin) * k) + 2;
            if (!small(width, 0, 255) || width > pgx_v.w || !small((int)(g->xAdvance * k + 0.5f), 0, 255)
                || !small((int)((float)g->bbox_xmin * k + 0.5f), -128, 127)) {
                pgx_v_error(PGX_VG_ERR_INVALID_ARGUMENTS);
                return 0;
            }

            columns += (uint32_t)width;
            if (f->kern_pairs && g->kern_length && g->kern_offset + g->kern_length > kerns)
                kerns = g->kern_offset + g->kern_length;
        }
    }

    if (height > pgx_i.tex[0].h)
        return 0; /* without an error, like the original library */

    if (!glyphs || !small(height, 1, 255) || !small(missing, 0, 255) || height > pgx_v.h) {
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
            o->bitmapOffset = bytes;
            o->width = (uint8_t)((int)((float)(g->bbox_xmax - g->bbox_xmin) * k) + 2);
            o->xAdvance = (uint8_t)(int)(g->xAdvance * k + 0.5f);
            o->xOffset = (int8_t)(int)((float)g->bbox_xmin * k + 0.5f);
            o->yOffset = 0;
            o->kern_offset = g->kern_offset;
            o->kern_length = f->kern_pairs ? g->kern_length : 0;
            bytes += (uint32_t)o->width * (uint32_t)height;
        }
    }

    for (size_t i = 0; i < kerns; i++) {
        nk[i].left = f->kern_pairs[i].left;
        nk[i].x_offset = (int8_t)(int)(f->kern_pairs[i].x_offset * k - 0.5f);
    }

    /* the glyph behind the last one is needed for the height of that one; whole words, as they are cleared */
    o->bitmapOffset = bytes;
    bytes = ((columns + 3) & ~3u) * (uint32_t)height;
    pgx_buffer_t bo = pgx_buffer_create_pool(pool, (int)bytes);
    void* p = bo.base_virt ? pgx_buffer_map(&bo) : 0;
    if (!p) {
        pgx_v_error(PGX_VG_ERR_BAD_BUFFER);
        pgx_host_free(n);
        return 0;
    }

    memset(p, 0, bytes);
    pgx_buffer_flush(&bo);
    pgx_buffer_unmap(&bo);
    const pgx_font_t whole = {.bo = bo,
                              .ranges = (const pgx_font_range_t*)(void*)(n + 1),
                              .bitmap_size = (int)bytes,
                              .bitmap = bo.base_virt,
                              .xAdvance = (uint8_t)missing,
                              .yAdvance = (uint8_t)height,
                              .bpp = 8,
                              .kern_pairs = kerns ? nk : 0};
    pgx_i_copy(n, &whole, sizeof whole);

    /* the glyphs, each with its bitmap as target */
    const pgx_i_tex target = pgx_i.tex[0];
    int clip[4];
    const bool masking = pgx_v.masking;
    const float base = (float)(int)(f->ascender * k + 0.5f);
    pgx_i_copy(clip, pgx_i.clip, sizeof clip);
    pgx_v.masking = false;
    /* The original library leaves these two as they are here. */
    pgx_v.blend = PGX_BL_SRC_OVER;
    pgx_v.quality = PGX_VG_QUALITY_MAXIMUM;
    pgx_v_paint q;
    pgx_v_paint_init(&q);
    q.color = 0xffffffffu;
    o = ng;
    for (const pgx_vg_font_range_t* r = f->ranges; r && r->glyphs; r++)
        for (uint32_t i = 0; i <= r->last - r->first; i++, o++) {
            const pgx_vg_glyph_t* g = &r->glyphs[i];
            if (!g->segment_length)
                continue;

            const pgx_v_shape s = {f->segment + g->segment_offset,
                                   g->segment_length,
                                   f->data + g->data_offset,
                                   g->data_length,
                                   1,
                                   1,
                                   0,
                                   0};
            const float box[4] = {g->bbox_xmin, g->bbox_ymin, g->bbox_xmax, g->bbox_ymax};
            const float m[9] = {k, 0, 1 - k * (float)g->bbox_xmin, 0, -k, base, 0, 0, 1};
            pgx_i.tex[0] = (pgx_i_tex){(uint32_t)bo.base_phys + o->bitmapOffset, format, 0, o->width, height, o->width};
            pgx_i.clip[0] = pgx_i.clip[1] = 0;
            pgx_i.clip[2] = o->width;
            pgx_i.clip[3] = height;
            pgx_i.lost |= PGX_LOST_TEX(0) | PGX_LOST_CLIP;
            pgx_v_draw(&s, box, m, &q, PGX_VG_FILL_NON_ZERO);
        }

    pgx_v.masking = masking;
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

pgx_font_t* pgx_vg_generate_raster_font(int size, int pool) {
    return raster_font(size, pool, PGX_A8);
}

pgx_font_t* pgx_vg_generate_raster_font_exact(int size, int pool) {
    return raster_font(size, pool, PGX_L8);
}

void pgx_vg_destroy_raster_font(pgx_font_t* n) {
    if (!n)
        return;

    pgx_buffer_destroy(&n->bo);
    pgx_host_free(n);
}
