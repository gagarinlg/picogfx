/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* Lines, polygons, circles, rounded rectangles, arcs. HARDWARE.md chapter 7.
   Filled shapes are cut at whole pixels and never cover a pixel twice, so translucent colours and textures work. */
#if defined(__GNUC__) && !defined(__clang__)
/* whatever the project is built with; and no calls of memcpy() and memset(), which may be slow, in place of loops */
#pragma GCC optimize ("O3", "no-tree-loop-distribute-patterns", "align-functions=16")
#endif

#include "pgx_internal.h"

#define E0 PGX_AA_E0
#define E1 PGX_AA_E1
#define E2 PGX_AA_E2
#define E3 PGX_AA_E3
#define TOLERANCE 0.12f                 /* height of an arc above its chord in pixels; the circle runs through the middle */

void pgx_set_raster_color(uint32_t rgba8888) { pgx_i.color = rgba8888; pgx_i_set(PGX_REG_DRAW_COLOR, rgba8888); }

/* ------------------------------------------------------------------ simple shapes */
void pgx_raster_pixel(int x, int y) { pgx_i_rect(x, y, x + 1, y + 1); }

/* Both ends are drawn. The registers of the two corners are those of vertices 0 and 1, which accept negative values. */
void pgx_raster_line(int x0, int y0, int x1, int y1)
{
    if (x0 == x1 || y0 == y1) {
        pgx_i_rect(pgx_i_min(x0, x1), pgx_i_min(y0, y1), pgx_i_max(x0, x1) + 1, pgx_i_max(y0, y1) + 1);
        return;
    }
    if (pgx_i.lost) pgx_i_restore(~PGX_LOST_GRAD);
    if (pgx_i.gradient) pgx_i_gradient(y0 < y1 ? x0 : x1, pgx_i_min(y0, y1));
    uint32_t *p = pgx_i_room(10);
    if (!p) return;
    pgx_i_put(&p, PGX_REG_VERTEX_X(0), (uint32_t)pgx_clamp(x0, -32768, 32767) << 16);
    pgx_i_put(&p, PGX_REG_VERTEX_Y(0), (uint32_t)pgx_clamp(y0, -32768, 32767) << 16);
    pgx_i_put(&p, PGX_REG_VERTEX_X(1), (uint32_t)pgx_clamp(x1, -32768, 32767) << 16);
    pgx_i_put(&p, PGX_REG_VERTEX_Y(1), (uint32_t)pgx_clamp(y1, -32768, 32767) << 16);
    pgx_i_put(&p, PGX_CMD_HOLD | PGX_REG_DRAW_CMD, PGX_DRAW_LINE | (pgx_i.gradient ? PGX_DRAW_GRADIENT : 0));
    pgx_i_end(p);
}

void pgx_raster_rect(int x, int y, int w, int h) { if (w > 0 && h > 0) pgx_i_rect(x, y, pgx_i_end_of(x, w), pgx_i_end_of(y, h)); }

void pgx_raster_quad_f(float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3)
{
    const float v[8] = { x0, y0, x1, y1, x2, y2, x3, y3 };
    if (pgx_i.cull) {
        float a = (x2 - x0) * (y3 - y1) - (x3 - x1) * (y2 - y0);                /* > 0: clockwise on the screen */
        if ((a > 0 && pgx_i.cull & PGX_CULL_CW) || (a < 0 && pgx_i.cull & PGX_CULL_CCW)) return;
    }
    pgx_i_quad(v, pgx_i.aa);
}

void pgx_raster_triangle_f(float x0, float y0, float x1, float y1, float x2, float y2)
{
    const float v[6] = { x0, y0, x1, y1, x2, y2 };
    float a = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);
    if (a == 0 || (a > 0 && pgx_i.cull & PGX_CULL_CW) || (a < 0 && pgx_i.cull & PGX_CULL_CCW)) return;
    pgx_i_tri(v, pgx_i.aa);
}

void pgx_raster_triangle_p0_f(float x0, float y0) { pgx_i.tri[0] = x0; pgx_i.tri[1] = y0; }
void pgx_raster_triangle_p1_f(float x1, float y1) { pgx_i.tri[2] = x1; pgx_i.tri[3] = y1; }
void pgx_raster_triangle_p2_f(float x2, float y2)
{
    pgx_i.tri[4] = x2; pgx_i.tri[5] = y2;
    pgx_raster_triangle_f(pgx_i.tri[0], pgx_i.tri[1], pgx_i.tri[2], pgx_i.tri[3], x2, y2);
}

#define FX(v) ((float)(v) * (1.0f / 65536.0f))
void pgx_raster_rect_f(float x, float y, float w, float h) { if (w > 0 && h > 0) { const float v[8] = { x, y, x + w, y, x + w, y + h, x, y + h }; pgx_i_quad(v, pgx_i.aa); } }
void pgx_raster_rect_fx(int x, int y, int w, int h) { pgx_raster_rect_f(FX(x), FX(y), FX(w), FX(h)); }
void pgx_raster_triangle(int x0, int y0, int x1, int y1, int x2, int y2) { pgx_raster_triangle_f((float)x0, (float)y0, (float)x1, (float)y1, (float)x2, (float)y2); }
void pgx_raster_triangle_fx(int x0, int y0, int x1, int y1, int x2, int y2) { pgx_raster_triangle_f(FX(x0), FX(y0), FX(x1), FX(y1), FX(x2), FX(y2)); }
void pgx_raster_quad(int x0, int y0, int x1, int y1, int x2, int y2, int x3, int y3) { pgx_raster_quad_f((float)x0, (float)y0, (float)x1, (float)y1, (float)x2, (float)y2, (float)x3, (float)y3); }
void pgx_raster_quad_fx(int x0, int y0, int x1, int y1, int x2, int y2, int x3, int y3) { pgx_raster_quad_f(FX(x0), FX(y0), FX(x1), FX(y1), FX(x2), FX(y2), FX(x3), FX(y3)); }

/* ------------------------------------------------------------------ rounded shapes */
static void quad(float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3, uint32_t aa)
{
    const float v[8] = { x0, y0, x1, y1, x2, y2, x3, y3 };
    pgx_i_quad(v, aa);
}

/* Quad i of a strip. v: corners at the start on one side, at the end on this side, at the end and at the start on the other side.
   Start and end are the edges E3 and E1 of the first quad and of every second one, else E1 and E3; the sides are E0 and E2. */
static void strip(const float *v, int i, uint32_t aa)
{
    if (!i || pgx_i.gradient) pgx_i_quad(v, aa);
    else pgx_i_strip(v + 2, i & 1, PGX_DRAW_QUAD | aa);
}

/* Rounded shapes are cut into horizontal strips over their full width: long runs of pixels are what the GPU does best. The outline is a
   polygon with a horizontal edge at the top and at the bottom, since only edges of a quad are smoothed, but not its tips. */
typedef struct {
    float    cx, y, x;                  /* middle; last level: position, half width */
    float    lo, hi;                    /* visible rows */
    int      part;                      /* number of quads in the strip that is being drawn */
    bool     begun;
    uint32_t sides, start, end;         /* smooth edges */
} tower;

static void level(tower *t, float y, float x, bool last)
{
    if (x > 30000) x = 30000;
    const float y0 = t->y, x0 = t->x;
    const bool begun = t->begun;
    t->y = y; t->x = x; t->begun = true;
    if (!begun || !(y > y0)) return;
    if (y < t->lo || y0 > t->hi) { t->part = 0; t->start = 0; return; }
    const int i = t->part++;
    const bool odd = i & 1, linked = i && !pgx_i.gradient;
    const uint32_t aa = t->sides | t->start | (!last || !t->end ? 0 : odd && linked ? E3 : E1);
    t->start = 0;
    if (linked) {
        uint32_t *p = pgx_i_room(10);
        if (p) pgx_i_end(pgx_i_strip_words(p, odd, t->cx - x, y, t->cx + x, y, PGX_DRAW_QUAD | aa));
        return;
    }

    const float v[8] = { t->cx - x0, y0, t->cx - x, y, t->cx + x, y, t->cx + x0, y0 };
    pgx_i_quad(v, aa);
}

static void round_shape(float x0, float y0, float x1, float y1, float r, int smooth)
{
    float w = x1 - x0, h = y1 - y0;
    if (!(w > 0 && h > 0)) return;
    r = pgx_i_maxf(0, pgx_i_minf(r, 0.5f * pgx_i_minf(w, h)));
    float d = r * 0.29289322f;                                  /* 1 - 1 / sqrt(2) */
    if (pgx_i_ceil(x0 + d) >= pgx_i_floor(x1 - d) || pgx_i_ceil(y0 + d) >= pgx_i_floor(y1 - d)) {                                 /* very small or thin: a polygon with the same area */
        float cut = r * 0.4634f, m = r > 0 ? cut : 0;           /* 4 corner triangles with (1 - pi / 4) r^2 each */
        if (m < 0.05f || (w < 1.5f && h < 1.5f)) {
            float k = m > 0 ? pgx_i_sqrt((w * h - 0.8584f * r * r) / (w * h)) : 1.0f, cx = 0.5f * (x0 + x1), cy = 0.5f * (y0 + y1);
            w *= 0.5f * k; h *= 0.5f * k;
            quad(cx - w, cy - h, cx + w, cy - h, cx + w, cy + h, cx - w, cy + h, smooth ? PGX_AA_ALL : 0);
        } else if (w >= h) {                                    /* left end, middle, right end */
            quad(x0 + m, y0, x1 - m, y0, x1 - m, y1, x0 + m, y1, smooth ? E0 | E2 : 0);
            quad(x0, y0 + m, x0 + m, y0, x0 + m, y1, x0, y1 - m, smooth ? E0 | E2 | E3 : 0);
            quad(x1 - m, y0, x1, y0 + m, x1, y1 - m, x1 - m, y1, smooth ? E0 | E1 | E2 : 0);
        } else {
            quad(x0, y0 + m, x1, y0 + m, x1, y1 - m, x0, y1 - m, smooth ? E1 | E3 : 0);
            quad(x0 + m, y0, x1 - m, y0, x1, y0 + m, x0, y0 + m, smooth ? E0 | E1 | E3 : 0);
            quad(x0, y1 - m, x1, y1 - m, x1 - m, y1, x0 + m, y1, smooth ? E1 | E2 | E3 : 0);
        }
        return;
    }
    /* n steps from the top edge to the side, the angle st each; the circle runs through the middle between corners and chords */
    tower t = { 0.5f * (x0 + x1), 0, 0, (float)pgx_i.clip[1] - 1, (float)pgx_i.clip[3] + 1, 0, false, smooth ? E0 | E2 : 0, smooth ? E3 : 0, smooth ? E1 : 0 };
    const int n = pgx_i_max(1, pgx_i_ceil(1.6f * pgx_i_sqrt(r) - 0.5f));
    const float st = 3.14159265f / (float)(2 * n + 1), sh = pgx_sin_r(0.5f * st), ch = pgx_cos_r(0.5f * st), sd = 2 * sh * ch, cd = 1 - 2 * sh * sh;
    const float ro = r * (1.5f - 0.5f * ch), a = 0.5f * w - r, ya = y0 + r, yb = y1 - r;
    for (int half = 0; half < 2; half++) {                      /* angle from the vertical axis: st / 2 + i * st */
        int from = 0, to = n;
        if (n > 12) {                                           /* large: only what can be seen */
            const float near = half ? yb - t.hi : t.lo - ya, far = half ? yb - t.lo : t.hi - ya;       /* rows measured from the centre, negative outwards */
            if (near > -ro) from = near >= 0 ? n : pgx_i_max(0, (int)(acosf(-near / ro) / st - 0.5f) - 1);
            if (far < 0) to = far <= -ro ? 0 : pgx_i_min(n, (int)(acosf(-far / ro) / st - 0.5f) + 2);
        }
        float s, c;
        const int first = half ? to : from;
        if (!first) { s = sh; c = ch; }
        else if (first == n) { s = 1; c = 0; }
        else { const float at = ((float)first + 0.5f) * st; s = pgx_sin_r(at); c = pgx_cos_r(at); }
        for (int i = first; half ? i >= from : i <= to; i += half ? -1 : 1) {
            const float x = i == n ? a + r : a + ro * s, y = i == n ? 0 : i ? ro * c : r;
            if (i < n || !half || yb > ya) level(&t, half ? yb + y : ya - y, x, half && !i);
            const float z = half ? c * cd + s * sd : c * cd - s * sd;
            s = half ? s * cd - c * sd : s * cd + c * sd;
            c = z;
        }
    }
}

void pgx_i_round_shape(float x0, float y0, float x1, float y1, float r, int smooth)
{
    const bool c = pgx_i_compose(x0, y0);
    round_shape(x0, y0, x1, y1, r, smooth);
    pgx_i_composed(c);
}

void pgx_raster_circle(float x, float y, float r)    { pgx_i_round_shape(x - r, y - r, x + r, y + r, r, 0); }
void pgx_raster_circle_aa(float x, float y, float r) { pgx_i_round_shape(x - r, y - r, x + r, y + r, r, 1); }
void pgx_raster_rounded_rect(int x0, int y0, int w, int h, int r) { pgx_i_round_shape((float)x0, (float)y0, (float)x0 + (float)w, (float)y0 + (float)h, (float)r, 0); }

/* ------------------------------------------------------------------ rings
   Quads between the inner and the outer arc. Neighbours share an edge with identical end points. */
static bool touches(const float *v, const float *box)
{
    const float x0 = pgx_i_minf(pgx_i_minf(v[0], v[2]), pgx_i_minf(v[4], v[6])), x1 = pgx_i_maxf(pgx_i_maxf(v[0], v[2]), pgx_i_maxf(v[4], v[6]));
    const float y0 = pgx_i_minf(pgx_i_minf(v[1], v[3]), pgx_i_minf(v[5], v[7])), y1 = pgx_i_maxf(pgx_i_maxf(v[1], v[3]), pgx_i_maxf(v[5], v[7]));
    return x0 <= box[2] && x1 >= box[0] && y0 <= box[3] && y1 >= box[1];
}
static void arc(float x, float y, float r, float w, float from, float to, int smooth, int first, int last)
{
    float ro = r + 0.5f * w, ri = pgx_i_maxf(r - 0.5f * w, 0), span = to - from;
    if (!(ro > 0 && w > 0) || !(span > 0)) return;
    float half = pgx_i_sqrt(8.0f * TOLERANCE / ro);                  /* angle of a chord at this tolerance */
    int n = pgx_i_max(1, pgx_i_ceil(pgx_i_minf(span * 0.017453293f / pgx_i_minf(half, 0.8f), 4000)));
    /* the circle runs through the middle between corner and middle of the chords */
    float k = 1.0f + 0.5f * (1.0f - pgx_cos(0.5f * span / (float)n));
    ro *= k; ri *= k;
    float c0 = pgx_cos(from), s0 = pgx_sin(from);
    const float cf = c0, sf = s0, cd = pgx_cos(span / (float)n), sd = pgx_sin(span / (float)n);
    const float ce = span >= 360.0f ? cf : pgx_cos(to), se = span >= 360.0f ? sf : pgx_sin(to);
    const float box[4] = { (float)pgx_i.clip[0] - 1, (float)pgx_i.clip[1] - 1, (float)pgx_i.clip[2] + 1, (float)pgx_i.clip[3] + 1 };
    const bool whole = x - ro >= box[0] && y - ro >= box[1] && x + ro <= box[2] && y + ro <= box[3], composed = pgx_i_compose(x - ro, y - ro);
    int i = 1, part = 0;                                        /* part: number of the quad in its strip */
    if (whole && ri > 0.01f && !pgx_i.gradient && n > 1) {      /* most frequent: a strip without interruption */
        const uint32_t sides = smooth ? E0 | E2 : 0;
        float c1 = c0 * cd - s0 * sd, s1 = s0 * cd + c0 * sd;
        const float v[8] = { x + ro * c0, y + ro * s0, x + ro * c1, y + ro * s1, x + ri * c1, y + ri * s1, x + ri * c0, y + ri * s0 };
        pgx_i_quad(v, sides | (first ? E3 : 0));

        for (i = 2; i <= n; i++) {
            const bool odd = !(i & 1);
            c0 = c1; s0 = s1;
            c1 = i == n ? ce : c0 * cd - s0 * sd;
            s1 = i == n ? se : s0 * cd + c0 * sd;
            uint32_t *p = pgx_i_room(10);
            if (!p) break;
            pgx_i_end(pgx_i_strip_words(p, odd, x + ro * c1, y + ro * s1, x + ri * c1, y + ri * s1, PGX_DRAW_QUAD | sides | (i < n || !last ? 0 : odd ? E3 : E1)));
        }
        i = n + 1;
    }
    for (; i <= n; i++) {
        float c1 = i == n ? ce : c0 * cd - s0 * sd, s1 = i == n ? se : s0 * cd + c0 * sd;
        const float v[8] = { x + ro * c0, y + ro * s0, x + ro * c1, y + ro * s1, x + ri * c1, y + ri * s1, x + ri * c0, y + ri * s0 };
        c0 = c1; s0 = s1;
        if (!whole && !touches(v, box)) { part = 0; continue; }    /* invisible pieces would only fill the list */
        if (ri > 0.01f) {
            const uint32_t start = E3, end = part & 1 && !pgx_i.gradient ? E3 : E1;
            strip(v, part, (smooth ? E0 | E2 : 0) | (i == 1 && first ? start : 0) | (i == n && last ? end : 0));
            part++;
        } else {
            const float t[6] = { v[0], v[1], v[2], v[3], x, y };
            pgx_i_tri(t, (smooth ? E0 : 0) | (i == n && last ? E1 : 0) | (i == 1 && first ? E2 : 0));
        }
    }
    pgx_i_composed(composed);
}

static void ring(float x, float y, float r, float w, int smooth)
{
    if (w <= 0 || r < 0) return;
    if (r - 0.5f * w <= 0.01f) pgx_i_round_shape(x - r - 0.5f * w, y - r - 0.5f * w, x + r + 0.5f * w, y + r + 0.5f * w, r + 0.5f * w, smooth);
    else arc(x, y, r, w, 0, 360, smooth, 0, 0);
}

static void open_arc(float x, float y, float r, float w, float a, float b, int smooth, int first, int last)
{
    float span = b - a;
    if (span < 0) span += 360.0f * (float)pgx_i_ceil(-span / 360.0f);
    if (span >= 360.0f) ring(x, y, r, w, smooth);
    else arc(x, y, r, w, a, a + span, smooth, first, last);
}

void pgx_raster_stroked_circle(float x, float y, float r, float w)    { ring(x, y, r, w, 0); }
void pgx_raster_stroked_circle_aa(float x, float y, float r, float w) { ring(x, y, r, w, 1); }
void pgx_raster_stroked_arc(float x0, float y0, float r, float w, float a, float b)    { open_arc(x0, y0, r, w, a, b, 0, 0, 0); }
void pgx_raster_stroked_arc_aa(float x0, float y0, float r, float w, float a, float b) { open_arc(x0, y0, r, w, a, b, 1, 0, 0); }
void pgx_raster_stroked_arc_aa_mask(float x0, float y0, float r, float w, float a, float b, uint32_t mask)
{
    open_arc(x0, y0, r, w, a, b, 1, (mask & PGX_AA_E0) != 0, (mask & PGX_AA_E2) != 0);
}

/* outline of a rounded rectangle, w wide, centred on the given edges; r: radius of the middle line */
static void frame_parts(float x0, float y0, float x1, float y1, float r, float w, int smooth)
{
    if (!(x1 > x0 && y1 > y0 && w > 0)) return;
    r = pgx_i_maxf(0, pgx_i_minf(r, 0.5f * pgx_i_minf(x1 - x0, y1 - y0)));
    float o = 0.5f * w, r_in = pgx_i_maxf(r, o);
    if (2 * r_in >= x1 - x0 || 2 * r_in >= y1 - y0) {
        if (x1 - x0 <= w || y1 - y0 <= w) { pgx_i_round_shape(x0 - o, y0 - o, x1 + o, y1 + o, r > 0 ? r + o : 0, smooth); return; }
        r_in = 0.5f * pgx_i_minf(x1 - x0, y1 - y0);
    }
    const float xa = x0 + r_in, xb = x1 - r_in, ya = y0 + r_in, yb = y1 - r_in;
    const uint32_t aa = smooth ? E0 | E2 : 0;
    if (xb > xa) {
        quad(xa, y0 - o, xb, y0 - o, xb, y0 + o, xa, y0 + o, aa);
        quad(xb, y1 + o, xa, y1 + o, xa, y1 - o, xb, y1 - o, aa);
    }
    if (yb > ya) {
        quad(x1 + o, ya, x1 + o, yb, x1 - o, yb, x1 - o, ya, aa);
        quad(x0 - o, yb, x0 - o, ya, x0 + o, ya, x0 + o, yb, aa);
    }
    if (r > 0 && r_in == r) {
        arc(xb, yb, r, w, 0, 90, smooth, 0, 0);
        arc(xa, yb, r, w, 90, 180, smooth, 0, 0);
        arc(xa, ya, r, w, 180, 270, smooth, 0, 0);
        arc(xb, ya, r, w, 270, 360, smooth, 0, 0);
    } else for (int i = 0; i < 4; i++) {                        /* square corner, on the outside as well if r = 0 */
        static const float from[4] = { 180, 270, 90, 0 };
        float cx = i & 1 ? x1 : x0, cy = i & 2 ? y1 : y0, ex = i & 1 ? xb : xa, ey = i & 2 ? yb : ya, sx = i & 1 ? 1.0f : -1.0f, sy = i & 2 ? 1.0f : -1.0f;
        if (r > 0) {                                            /* the outside is round, the inside has no room for it: quarter disc, two rectangles */
            const float ax = cx - sx * r, ay = cy - sy * r, bx = cx - sx * o, by = cy - sy * o;
            arc(ax, ay, 0.5f * (r + o), r + o, from[i], from[i] + 90, smooth, 0, 0);
            quad(ax, cy + sy * o, bx, cy + sy * o, bx, by, ax, by, smooth ? E0 : 0);
            quad(cx + sx * o, ay, cx + sx * o, by, ax, by, ax, ay, smooth ? E0 : 0);
            continue;
        }
        quad(cx + sx * o, cy + sy * o, ex, cy + sy * o, ex, cy - sy * o, cx + sx * o, cy - sy * o, smooth ? E0 | E3 : 0);
        if (r_in > o) quad(cx + sx * o, cy - sy * o, cx - sx * o, cy - sy * o, cx - sx * o, ey, cx + sx * o, ey, smooth ? E1 | E3 : 0);
    }
}

static void frame(float x0, float y0, float x1, float y1, float r, float w, int smooth)
{
    const bool c = pgx_i_compose(x0 - 0.5f * w, y0 - 0.5f * w);
    frame_parts(x0, y0, x1, y1, r, w, smooth);
    pgx_i_composed(c);
}

/* ------------------------------------------------------------------ shapes with a colour */
void pgx_clear(uint32_t rgba8888)
{
    static const pgx_word fill = { LO_OUT, HI_END | HI_R0 };
    int gradient = pgx_i.gradient;
    pgx_i.gradient = 0;
    pgx_i_restore(~(PGX_LOST_BLEND | PGX_LOST_GRAD));
    uint32_t still = pgx_i.lost & PGX_LOST_GRAD;
    pgx_i.lost = 0;
    pgx_i_set(PGX_REG_ROP, 1);
    pgx_i_code(CODE(pgx_i_program(&fill, 1)));
    pgx_set_raster_color(rgba8888);
    const pgx_i_tex *t = &pgx_i.tex[0];
    if (t->format == PGX_RGB565 && t->w > 0 && t->h > 0 && !((t->base | (uint32_t)t->stride | 2u * (uint32_t)pgx_i.clip[0]) & 3) && (t->w <= pgx_i.clip[2] ? !(t->w & 1) : !(pgx_i.clip[2] & 1))) {
        /* The GPU fills one pixel per cycle whatever its size, so two pixels are written as one of 32 bits */
        uint32_t c = (rgba8888 >> 3 & 31) << 11 | (rgba8888 >> 10 & 63) << 5 | (rgba8888 >> 19 & 31);
        pgx_i_tex d = { t->base, PGX_RGBA8888, 0, t->w / 2, t->h, t->stride };
        pgx_i_tex_regs(0, &d);
        pgx_i_set(PGX_REG_DRAW_COLOR, c << 16 | c);
        pgx_i_clip(pgx_i.clip[0] / 2, pgx_i.clip[1], pgx_i.clip[2] / 2, pgx_i.clip[3]);
        pgx_i_rect(0, 0, d.w, d.h);
        pgx_i_tex_regs(0, t);
        pgx_i_set(PGX_REG_DRAW_COLOR, rgba8888);
        pgx_i_clip(pgx_i.clip[0], pgx_i.clip[1], pgx_i.clip[2], pgx_i.clip[3]);
        const int x1 = pgx_i_min(t->w, pgx_i.clip[2]), y1 = pgx_i_min(t->h, pgx_i.clip[3]);
        pgx_i_rect(x1 - 1, y1 - 1, x1, y1);                     /* so that the dirty region reaches the real corner */
    } else pgx_i_rect(0, 0, t->w > 0 ? t->w : 0x7fff, t->h > 0 ? t->h : 0x7fff);
    pgx_i.gradient = gradient;
    pgx_i.lost = still | PGX_LOST_BLEND;
}

void pgx_clear_depth(uint32_t val)
{
    if (!(pgx_i_dev.config & PGX_CONFIG_DEPTH) || pgx_i.tex[3].w <= 0) return;
    static const pgx_word fill = { LO_OUT | 3u << 7, HI_END | HI_R0 };
    pgx_i_restore(~(PGX_LOST_BLEND | PGX_LOST_GRAD));
    uint32_t still = pgx_i.lost & PGX_LOST_GRAD;
    pgx_i.lost = 0;
    pgx_i_set(PGX_REG_ROP, 1);
    pgx_i_code(CODE(pgx_i_program(&fill, 1)));
    pgx_set_raster_color(val);
    pgx_i_rect(0, 0, pgx_i.tex[3].w, pgx_i.tex[3].h);
    pgx_i.lost = still | PGX_LOST_BLEND;
}

void pgx_draw_line(int x0, int y0, int x1, int y1, uint32_t c) { pgx_set_raster_color(c); pgx_raster_line(x0, y0, x1, y1); }

void pgx_draw_line_aa(float x0, float y0, float x1, float y1, float w, uint32_t c)
{
    float dx = x1 - x0, dy = y1 - y0, l = pgx_i_sqrt(dx * dx + dy * dy);
    if (!(l > 0) || !(w > 0)) return;
    float nx = -dy * 0.5f * w / l, ny = dx * 0.5f * w / l;
    pgx_set_raster_color(c);
    quad(x0 + nx, y0 + ny, x1 + nx, y1 + ny, x1 - nx, y1 - ny, x0 - nx, y0 - ny, PGX_AA_ALL);
}

/* Pixels whose centre is nearest to the outline: one per column in the flat and one per row in the steep part of the arcs, drawn in
   runs. x0, y0, x1, y1: centres of the four arcs; the runs at the vertices of the arcs contain the straight lines between them. */
static void outline_pixels(int x0, int y0, int x1, int y1, int r)
{
    const float m = (float)r - 0.5f;
    const bool composed = pgx_i_compose((float)(x0 - r), (float)(y0 - r));
    for (int i = 0, end; i < r; i = end) {
        int j = pgx_i_round(pgx_i_sqrt(pgx_i_maxf(m * m - ((float)i + 0.5f) * ((float)i + 0.5f), 0)) - 0.5f);
        if (j < i) break;
        for (end = i + 1; end <= j && end < r; end++) {
            float d = (float)end + 0.5f, e = (float)j;
            if (pgx_i_maxf(m * m - d * d, 0) < e * e) break;    /* another row begins */
        }
        const int k = end > j ? j : end;                        /* the pixel on the diagonal belongs to the row */
        if (!i) {
            pgx_i_rect(x0 - end, y0 - 1 - j, x1 + end, y0 - j);
            pgx_i_rect(x0 - end, y1 + j, x1 + end, y1 + j + 1);
            pgx_i_rect(x0 - 1 - j, y0 - k, x0 - j, y1 + k);
            pgx_i_rect(x1 + j, y0 - k, x1 + j + 1, y1 + k);
        } else for (int s = 0; s < 4; s++) {
            const bool left = s & 1, top = s & 2;
            const int px = left ? x0 - end : x1 + i, py = top ? y0 - 1 - j : y1 + j, qx = left ? x0 - 1 - j : x1 + j, qy = top ? y0 - k : y1 + i;
            pgx_i_rect(px, py, px + end - i, py + 1);
            if (k > i) pgx_i_rect(qx, qy, qx + 1, qy + k - i);
        }
    }
    pgx_i_composed(composed);
}

void pgx_draw_circle(int x, int y, int r, uint32_t c)
{
    if (r <= 0 || r > 0xffff || x < -0x20000 || x > 0x20000 || y < -0x20000 || y > 0x20000) return;     /* far outside */
    pgx_set_raster_color(c);
    if (r <= 1) { pgx_i_rect(x - 1, y - 1, x + 1, y + 1); return; }
    outline_pixels(x, y, x, y, r);
}

void pgx_draw_circle_aa(float x, float y, float r, float w, uint32_t c) { pgx_set_raster_color(c); ring(x, y, r, w, 1); }

void pgx_draw_rect(int x, int y, int w, int h, uint32_t c)
{
    if (w <= 0 || h <= 0) return;
    pgx_set_raster_color(c);
    const int x1 = pgx_i_end_of(x, w), y1 = pgx_i_end_of(y, h);
    if (w <= 2 || h <= 2) { pgx_i_rect(x, y, x1, y1); return; }
    const bool composed = pgx_i_compose((float)x, (float)y);
    pgx_i_rect(x, y, x1, y + 1);
    pgx_i_rect(x, y1 - 1, x1, y1);
    pgx_i_rect(x, y + 1, x + 1, y1 - 1);
    pgx_i_rect(x1 - 1, y + 1, x1, y1 - 1);
    pgx_i_composed(composed);
}

void pgx_draw_rounded_rect(int x0, int y0, int w, int h, int r, uint32_t c)
{
    r = pgx_i_min(r, pgx_i_min(w, h) / 2);
    if (r <= 0) { pgx_draw_rect(x0, y0, w, h, c); return; }
    if (w <= 2 || h <= 2) { pgx_fill_rect(x0, y0, w, h, c); return; }
    pgx_set_raster_color(c);
    outline_pixels(x0 + r, y0 + r, pgx_i_end_of(x0, w) - r, pgx_i_end_of(y0, h) - r, r);
}

void pgx_fill_circle(int x, int y, int r, uint32_t c) { pgx_set_raster_color(c); pgx_raster_circle((float)x, (float)y, (float)r); }
void pgx_fill_circle_aa(float x, float y, float r, uint32_t c) { pgx_set_raster_color(c); pgx_raster_circle_aa(x, y, r); }
void pgx_fill_rounded_rect(int x0, int y0, int w, int h, int r, uint32_t c) { pgx_set_raster_color(c); pgx_raster_rounded_rect(x0, y0, w, h, r); }
void pgx_fill_rounded_rect_aa(float x, float y, float w, float h, float r, uint32_t c) { pgx_set_raster_color(c); pgx_i_round_shape(x, y, x + w, y + h, r, 1); }
void pgx_draw_rounded_rect_aa(float x, float y, float w, float h, float r, float border, uint32_t c) { pgx_set_raster_color(c); frame(x, y, x + w, y + h, r, border, 1); }
void pgx_fill_triangle(int x0, int y0, int x1, int y1, int x2, int y2, uint32_t c) { pgx_set_raster_color(c); pgx_raster_triangle(x0, y0, x1, y1, x2, y2); }
void pgx_fill_triangle_f(float x0, float y0, float x1, float y1, float x2, float y2, uint32_t c) { pgx_set_raster_color(c); pgx_raster_triangle_f(x0, y0, x1, y1, x2, y2); }
void pgx_fill_rect(int x, int y, int w, int h, uint32_t c) { pgx_set_raster_color(c); pgx_raster_rect(x, y, w, h); }
void pgx_fill_rect_f(float x, float y, float w, float h, uint32_t c) { pgx_set_raster_color(c); pgx_raster_rect_f(x, y, w, h); }
void pgx_fill_quad(int x0, int y0, int x1, int y1, int x2, int y2, int x3, int y3, uint32_t c) { pgx_set_raster_color(c); pgx_raster_quad(x0, y0, x1, y1, x2, y2, x3, y3); }
void pgx_fill_quad_f(float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3, uint32_t c) { pgx_set_raster_color(c); pgx_raster_quad_f(x0, y0, x1, y1, x2, y2, x3, y3); }

/* The direction of the corners, > 0: clockwise on the screen. Triangles without area are left out as well. */
static bool shown(const float *a, const float *b, const float *c, bool turned)
{
    float area = (b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1]);
    if (turned) area = -area;

    return area != 0 && !(area > 0 && pgx_i.cull & PGX_CULL_CW) && !(area < 0 && pgx_i.cull & PGX_CULL_CCW);
}

/* Every triangle takes over two corners from the one before, which stay in the registers. */
static void linked_triangles(const float *v, int n, int stride, bool fan)
{
    if (pgx_i.lost) pgx_i_restore(~PGX_LOST_GRAD);
    const uint32_t cmd = PGX_DRAW_TRIANGLE | pgx_i.aa;
    uint32_t *p = pgx_i_room(8);
    if (!p) return;
    pgx_i_end(pgx_i_vertex(pgx_i_vertex(p, 0, v), 1, v + stride));

    const float *a = v, *b = v + stride;
    for (int i = 2, slot = 2; i < n; i++) {
        const float *c = b + stride;
        p = pgx_i_room(6);
        if (!p) return;
        p = pgx_i_vertex(p, slot, c);
        if (shown(a, b, c, !fan && i & 1)) pgx_i_put(&p, PGX_CMD_HOLD | PGX_REG_DRAW_CMD, cmd);
        pgx_i_end(p);

        if (fan) slot = 3 - slot;                               /* the common corner stays in 0 */
        else { slot = slot == 2 ? 0 : slot + 1; a = b; }
        b = c;
    }
}

static void triangles(const float *v, int n, int stride, bool fan)
{
    const uint32_t aa = pgx_i.aa;
    if (n < 3) return;
    if (!pgx_i.gradient && (!aa || (aa & E0 && aa & E1 && aa & (E2 | E3)))) {
        linked_triangles(v, n, stride, fan);
        return;
    }

    /* here it matters which corner is the first */
    float low[2] = { 1e9f, 1e9f };
    if (pgx_i.gradient) for (int i = 0; i < n; i++) { low[0] = pgx_i_minf(low[0], v[i * stride]); low[1] = pgx_i_minf(low[1], v[i * stride + 1]); }
    const bool composed = pgx_i_compose(low[0], low[1]);
    for (int i = 2; i < n; i++) {
        const float *a = fan ? v : v + (i - 2) * stride, *b = v + (i - 1) * stride, *c = v + i * stride;
        if (!fan && i & 1) pgx_raster_triangle_f(b[0], b[1], a[0], a[1], c[0], c[1]);           /* keep the direction */
        else pgx_raster_triangle_f(a[0], a[1], b[0], b[1], c[0], c[1]);
    }
    pgx_i_composed(composed);
}
void pgx_fill_triangle_strip_f(float *v, int n, int stride, uint32_t c) { pgx_set_raster_color(c); triangles(v, n, stride, false); }
void pgx_fill_triangle_fan_f(float *v, int n, int stride, uint32_t c)   { pgx_set_raster_color(c); triangles(v, n, stride, true); }

/* Outline of a convex polygon, w wide, centred on the edges, corners mitred. */
static void outline(const float *v, int n, float w)
{
    float area = 0, p[4][4], h = 0.5f * w;
    if (!(w > 0)) return;
    for (int i = 0; i < n; i++) { const float *a = v + 2 * i, *b = v + 2 * ((i + 1) % n); area += a[0] * b[1] - b[0] * a[1]; }
    float sign = area > 0 ? 1.0f : -1.0f;
    for (int i = 0; i < n; i++) {
        const float *a = v + 2 * ((i + n - 1) % n), *b = v + 2 * i, *c = v + 2 * ((i + 1) % n);
        float ux = b[0] - a[0], uy = b[1] - a[1], vx = c[0] - b[0], vy = c[1] - b[1], lu = pgx_i_sqrt(ux * ux + uy * uy), lv = pgx_i_sqrt(vx * vx + vy * vy);
        if (!(lu > 0 && lv > 0)) return;
        /* normals to the outside; the mitre is their sum, scaled so that the distance to both edges is h */
        float mx = sign * (uy / lu + vy / lv), my = -sign * (ux / lu + vx / lv), l2 = mx * mx + my * my;
        if (l2 < 0.0001f) return;
        float k = 2.0f * h / l2;
        p[i][0] = b[0] + mx * k; p[i][1] = b[1] + my * k;
        p[i][2] = b[0] - mx * k; p[i][3] = b[1] - my * k;
    }
    float low[2] = { p[0][0], p[0][1] };
    for (int i = 0; i < n; i++) { low[0] = pgx_i_minf(low[0], pgx_i_minf(p[i][0], p[i][2])); low[1] = pgx_i_minf(low[1], pgx_i_minf(p[i][1], p[i][3])); }
    const bool composed = pgx_i_compose(low[0], low[1]);
    for (int i = 0; i < n; i++) {
        const float *a = p[i], *b = p[(i + 1) % n];
        quad(a[0], a[1], b[0], b[1], b[2], b[3], a[2], a[3], E0 | E2);
    }
    pgx_i_composed(composed);
}

void pgx_draw_triangle_aa(float x0, float y0, float x1, float y1, float x2, float y2, float border, uint32_t c)
{
    const float v[6] = { x0, y0, x1, y1, x2, y2 };
    float a = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);
    float s = pgx_i_sqrt((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0)) + pgx_i_sqrt((x2 - x1) * (x2 - x1) + (y2 - y1) * (y2 - y1)) + pgx_i_sqrt((x0 - x2) * (x0 - x2) + (y0 - y2) * (y0 - y2));
    pgx_set_raster_color(c);
    if (!(s > 0)) return;
    if (fabsf(a) / s <= 0.5f * border) {                        /* no hole left: the outer triangle */
        float k = 1.0f + 0.5f * border * s / pgx_i_maxf(fabsf(a), 0.001f), d0 = pgx_i_sqrt((x2 - x1) * (x2 - x1) + (y2 - y1) * (y2 - y1)) / s, d1 = pgx_i_sqrt((x0 - x2) * (x0 - x2) + (y0 - y2) * (y0 - y2)) / s, d2 = 1.0f - d0 - d1;
        float cx = d0 * x0 + d1 * x1 + d2 * x2, cy = d0 * y0 + d1 * y1 + d2 * y2, o[6];
        for (int i = 0; i < 6; i++) o[i] = (i & 1 ? cy : cx) + (v[i] - (i & 1 ? cy : cx)) * k;
        pgx_i_tri(o, PGX_AA_ALL);
        return;
    }
    outline(v, 3, border);
}

void pgx_draw_quad_aa(float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3, float border, uint32_t c)
{
    const float v[8] = { x0, y0, x1, y1, x2, y2, x3, y3 };
    pgx_set_raster_color(c);
    outline(v, 4, border);
}
