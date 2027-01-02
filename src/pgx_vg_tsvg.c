/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* TSVG files. HARDWARE.md, appendix B.4. The file is a FlatBuffer: a table begins with the distance back to its list of
   fields, which gives the place of every field in the table; strings and vectors begin with their length. */
#if defined(__GNUC__) && !defined(__clang__)
/* whatever the project is built with; and no calls of memcpy() and memset(), which may be slow, in place of loops */
#pragma GCC optimize("O3", "no-tree-loop-distribute-patterns", "align-functions=16", "fp-contract=off")
#endif

#include "pgx_vg_internal.h"

typedef const uint8_t* bytes;

static uint32_t u16(bytes p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8;
}

static uint32_t u32(bytes p) {
    return u16(p) | u16(p + 2) << 16;
}

static bytes field(bytes t, uint32_t i) {
    bytes v = t - (int32_t)u32(t);
    uint32_t at = 4 + 2 * i, o = at + 2 <= u16(v) ? u16(v + at) : 0;
    return o ? t + o : 0;
}

static float number(bytes t, uint32_t i, float missing) {
    bytes p = field(t, i);

    union bits_u {
        uint32_t u;
        float f;
    } v;

    if (!p)
        return missing;

    v.u = u32(p);

    return v.f;
}

static int byte(bytes t, uint32_t i, int missing) {
    bytes p = field(t, i);
    return p ? *p : missing;
}

/* table, vector or string */
static bytes target(bytes t, uint32_t i) {
    bytes p = field(t, i);
    return p ? p + u32(p) : 0;
}

static uint32_t length(bytes v) {
    return v ? u32(v) : 0;
}

static const float* floats(bytes v) {
    return (const float*)(const void*)(v + 4);
} /* FlatBuffers aligns them */

static bool matrix(bytes t, uint32_t i, const float* outer, float* m) {
    bytes v = target(t, i);
    if (length(v) >= 9) {
        pgx_v_mul(outer, floats(v), m);
        return true;
    }

    pgx_i_copy9(m, outer);

    return false;
}

static bytes root(const void* buffer) {
    bytes p = buffer;
    if (p && !((uintptr_t)p & 3) && !memcmp(p + 4, "TSVG", 4))
        return p + u32(p);

    pgx_v_error(p ? PGX_VG_ERR_EMPTY_TSVG : PGX_VG_ERR_BAD_BUFFER);
    return 0;
}

void pgx_vg_tsvg_disable_feature(uint32_t feature) {
    pgx_v.tsvg_off |= feature;
}

void pgx_vg_get_tsvg_resolution(const void* buffer, uint32_t* width, uint32_t* height) {
    bytes r = root(buffer);
    float w = r ? number(r, 1, 0) : 0, h = r ? number(r, 2, 0) : 0;
    if (width)
        *width = w > 0 ? (uint32_t)w : 0;
    if (height)
        *height = h > 0 ? (uint32_t)h : 0;
}

/* All gradients of all files use one object. Its colours are written by the GPU between the shapes. */
static bool gradient(bytes t, pgx_v_paint* q) {
    bytes stops = target(t, 8), colors = target(t, 9);
    const uint32_t n = length(colors); /* without any it goes from black to white */
    pgx_color_var_t c[PGX_VG_PAINT_MAX_GRAD_STOPS];
    if (length(stops) < n || n > PGX_VG_PAINT_MAX_GRAD_STOPS) {
        pgx_v_error(PGX_VG_ERR_INVALID_GRAD_STOPS);
        return false;
    }

    if (!pgx_v.tsvg_grad && !(pgx_v.tsvg_grad = pgx_vg_grad_create()))
        return false;

    for (uint32_t i = 0; i < n; i++) {
        uint32_t v = u32(colors + 4 + 4 * i);
        c[i] = (pgx_color_var_t){(float)(v & 255), (float)(v >> 8 & 255), (float)(v >> 16 & 255), (float)(v >> 24)};
    }

    pgx_vg_grad_set(pgx_v.tsvg_grad, (int)n, stops ? (float*)(uintptr_t)floats(stops) : 0, c);
    q->grad = pgx_v.tsvg_grad;
    q->wrap = (uint8_t)(byte(t, 7, 0) & 0xf); /* with the filter bits, like the original library */
    if (field(t, 10) && byte(t, 10, 1) == 0) {
        q->type = PGX_VG_PAINT_GRAD_RADIAL;
        q->numbers = PGX_V_CIRCLES;
        q->g[0] = number(t, 4, 0);
        q->g[1] = number(t, 5, 0);
        q->g[2] = number(t, 6, 0.5f);
        q->g[3] = number(t, 11, 0.5f);
        if (pgx_v_plain(q)) /* the original library then paints it black */
            q->color = 0xff000000u;
    } else {
        q->type = PGX_VG_PAINT_GRAD_LINEAR;
        q->numbers = PGX_V_LINE;
        if ((q->wrap & PGX_TEX_MIRROR) == PGX_TEX_BORDER)
            q->wrap &= 1;
        for (uint32_t i = 0; i < 4; i++)
            q->g[i] = number(t, i, 0);
    }

    return true;
}

static bool paint(bytes t, pgx_v_paint* q) {
    pgx_v_paint_init(q);
    q->locked = true;
    bytes c = field(t, 1), g = target(t, 2);
    if (c)
        q->color = u32(c);
    q->opacity = pgx_i_minf(1, pgx_i_maxf(0, number(t, 4, 1)));

    return !g || gradient(g, q);
}

static void default_style(void) {
    pgx_v.cap0 = pgx_v.cap1 = PGX_VG_CAP_BUTT;
    pgx_v.join = PGX_VG_JOIN_BEVEL;
    pgx_v.miter = 4;
    pgx_v.dashes = 0;
}

static void stroke_style(bytes t) {
    if (!t)
        return;

    /* a bit each: without dashes there are neither caps nor joins of the file */
    const int j = byte(t, 0, 0), c = byte(t, 1, 0);
    if (!(pgx_v.tsvg_off & PGX_VG_TSVG_DISABLE_JOINS)) {
        if (j < (int)PGX_VG_JOIN_MAX)
            pgx_v.join = (uint8_t)j;
        pgx_v.miter = number(t, 2, 4);
    }

    if (!(pgx_v.tsvg_off & PGX_VG_TSVG_DISABLE_CAPS) && c < (int)PGX_VG_CAP_MAX)
        pgx_v.cap0 = pgx_v.cap1 = (uint8_t)c;

    if ((pgx_v.tsvg_off & PGX_VG_TSVG_DISABLE_DASHING) == PGX_VG_TSVG_DISABLE_DASHING)
        return;

    const bytes d = target(t, 3), n = field(t, 4);
    pgx_v.dashes = 0;
    if (!d && n && u32(n)) {
        pgx_v_error(PGX_VG_ERR_INVALID_ARGUMENTS);
    } else if (d && n && u32(n)) {
        const uint32_t k = u32(n);
        pgx_vg_stroke_set_dash_pattern(floats(d), k < length(d) ? k : length(d));
        pgx_v.dash_phase = number(t, 5, 0);
        pgx_v.dash_reset = true; /* every part of a path begins with the first dash */
    }
}

/* Does a path have everything that the original library asks for? */
static bool complete(bytes seg, bytes data, bytes box) {
    const uint32_t error = !seg || !data || !box           ? PGX_VG_ERR_BAD_BUFFER
                           : !length(seg) || !length(data) ? PGX_VG_ERR_INVALID_ARGUMENTS
                                                           : 0;
    if (error)
        pgx_v_error(error | PGX_VG_ERR_INVALID_VERTEX_DATA);

    return !error;
}

static void draw(bytes s, const float* outer, pgx_v_paint* q, bool apart) {
    float m[9];
    bytes p = target(s, 0), d = target(s, 4), x = target(s, 5);
    bytes seg = p ? target(p, 0) : 0, data = p ? target(p, 1) : 0, box = p ? target(p, 3) : 0;
    if (p && complete(seg, data, box)) {
        float own[4];
        const pgx_v_shape c = {seg + 4, length(seg), floats(data), length(data), 1, 1, 0, 0};
        if (length(box) >= 4)
            memcpy(own, floats(box), sizeof own);
        else if (!pgx_v_bounds(&c, own))
            pgx_v_error(PGX_VG_ERR_INVALID_VERTEX_DATA);
        matrix(p, 2, outer, m);
        pgx_v_draw_checked(&c, own, m, q);
    }

    if (d) {
        pgx_matrix3x3_t t;
        void* h = (void*)(uintptr_t)q;
        bool global = pgx_v.has_global;
        matrix(d, 14, outer, m);
        pgx_i_copy9(&t[0][0], m);
        pgx_v.has_global = false; /* contained in outer */
        float rx = number(d, 9, 0), ry = number(d, 10, 0);
        switch (byte(d, 0, 0)) {
        case 1:
            /* unlike in SVG files a missing radius is not the same as the other one */
            pgx_vg_draw_rounded_rect(number(d, 1, 0), number(d, 2, 0), number(d, 7, 0), number(d, 8, 0), rx, ry, t, h);
            break;
        case 2:
            pgx_vg_draw_line(number(d, 3, 0), number(d, 4, 0), number(d, 5, 0), number(d, 6, 0), t, h);
            break;
        case 3:
            pgx_vg_draw_ellipse(number(d, 12, 0), number(d, 13, 0), rx, ry, t, h);
            break;
        case 4:
            pgx_vg_draw_circle(number(d, 12, 0), number(d, 13, 0), number(d, 11, 0), t, h);
            break;
        default:
            break;
        }

        pgx_v.has_global = global;
    }

    if (x && target(x, 3) && !pgx_v.font) {
        pgx_v_error(PGX_VG_ERR_NO_BOUND_FONT);
    } else if (x && target(x, 3)) {
        matrix(x, 4, outer, m);
        pgx_vg_set_font_size(number(x, 2, 12));
        const char* string = (const char*)target(x, 3) + 4;
        if (!apart && q->type == PGX_VG_PAINT_GRAD_LINEAR) {
            /* The original library does not use the end of the gradient for text, but the size of the text. */
            float width, height;
            pgx_vg_string_get_bbox(string, &width, &height, 0, false);
            q->g[2] = q->g[0] + width;
            q->g[3] = q->g[1] + height;
        }

        /* In the original library the paint of a text does not move with the text, only with the whole file. */
        float global[9];
        const bool had_global = pgx_v.has_global;
        pgx_i_copy9(global, pgx_v.global);
        pgx_i_copy9(pgx_v.global, apart ? m : outer);
        pgx_v.has_global = true;
        q->locked = false;
        if (!apart && pgx_v.rule != PGX_VG_STROKE)
            pgx_v.rule = PGX_VG_FILL_NON_ZERO; /* whatever the file says */
        pgx_v_text(q, string, number(x, 0, 0), number(x, 1, 0) - (float)pgx_vg_get_ascender_pt(),
                   apart ? 1e30f : (float)pgx_v.text_w, apart ? 1e30f : (float)pgx_v.text_h, 0, m);
        pgx_i_copy9(pgx_v.global, global);
        pgx_v.has_global = had_global;
    }
}

/* apart: every line without a style has the default one */
static void draw_file(const void* buffer, bool apart) {
    const bytes r = root(buffer), list = r ? target(r, 0) : 0;
    if (!list)
        return;

    float outer[9], global[9];
    static const float none[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    pgx_i_copy9(global, none);
    if (pgx_v.has_global) /* without its last row, like everywhere */
        for (int i = 0; i < 6; i++)
            global[i] = pgx_v.global[i];

    const bool moved = matrix(r, 3, global, outer) && memcmp(floats(target(r, 3)), none, sizeof none) != 0;
    const uint32_t blend = pgx_v.blend;
    const uint8_t rule = pgx_v.rule;
    pgx_v.blend = PGX_BL_SRC_OVER | PGX_BLOP_SRC_PREMULT;

    for (uint32_t i = 0; i < length(list); i++) {
        const bytes e = list + 4 + 4 * i, s = e + u32(e), fill = target(s, 1), line = target(s, 2);
        pgx_v_paint q;
        if (fill && paint(fill, &q)) {
            pgx_v.rule = byte(s, 3, 0) ? PGX_VG_FILL_NON_ZERO : PGX_VG_FILL_EVEN_ODD;
            draw(s, outer, &q, apart);
        }

        if (line && number(line, 3, 1) > 0 && paint(line, &q)) {
            const bytes style = target(s, 6);
            pgx_v.rule = PGX_VG_STROKE;
            pgx_v.width = number(line, 3, 1);
            if (apart && !style)
                default_style();
            const bool reset = pgx_v.dash_reset;
            stroke_style(style);
            draw(s, outer, &q, apart);
            pgx_v.dash_reset = reset;
        }
    }

    pgx_v.blend = blend;
    pgx_v.rule = rule;
    if (moved && !pgx_v.has_global) /* The original library uses the global matrix for that and switches it off now. */
        pgx_v.last_kept = true;
}

void pgx_vg_draw_tsvg(const void* buffer) {
    draw_file(buffer, false);
}

void pgx_vg_draw_tsvg_isolated(const void* buffer) {
    (void)pgx_vg_get_ascender_pt(); /* now the scale of the font is that of its size */
    const pgx_v_context old = pgx_v;
    draw_file(buffer, true);

    pgx_v.width = old.width;
    pgx_v.cap0 = old.cap0;
    pgx_v.cap1 = old.cap1;
    pgx_v.join = old.join;
    pgx_v.miter = old.miter;
    pgx_v.dash = old.dash;
    pgx_v.dash_pair[0] = old.dash_pair[0];
    pgx_v.dash_pair[1] = old.dash_pair[1];
    pgx_v.dashes = old.dashes;
    pgx_v.dash_total = old.dash_total;
    pgx_v.dash_phase = old.dash_phase;
    pgx_v.font_scale = old.font_scale;
}
