/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* Vector graphics: stencil, paths, strokes, paints. HARDWARE.md 11.3 (vector unit) and 11.7 (without it).
 *
   A shape is collected in the stencil as winding numbers with fractions at the edges: 0x80 is zero, one winding is 8
   steps with the vector unit and 16 without. Then the box around the shape is drawn with the paint, and the program
   makes the stencil the coverage. Shapes whose whole outline can be seen from one point are drawn directly instead. */
#if defined(__GNUC__) && !defined(__clang__)
/* whatever the project is built with; and no calls of memcpy() and memset(), which may be slow, in place of loops */
#pragma GCC optimize("O3", "no-tree-loop-distribute-patterns", "align-functions=16", "fp-contract=off")
#endif
/* Joined operations (fp-contract) round differently from the original library, and the last bits of a corner decide
   about pixels. */
#if defined(__clang__)
#pragma STDC FP_CONTRACT OFF
#endif

#include "pgx_vg_internal.h"

PGX_THREAD_LOCAL pgx_v_context pgx_v;

#define GUARD 8192.0f /* coordinates beyond it are cut, far inside the 16.16 range */
#define REACH 32000   /* coordinates of a path that the vector unit still transforms itself */
#define LOST  (PGX_LOST_BLEND | PGX_LOST_CONST | PGX_LOST_COLOR | PGX_LOST_TEX(1) | PGX_LOST_TEX(2) | PGX_LOST_TEX(3))
#define ZERO  4 /* operand C = C0, which is 0 during all of this */

uint32_t pgx_v_error(uint32_t e) {
    pgx_v.error |= e;
    return e;
}

void pgx_vg_set_error(uint32_t error) {
    pgx_v_error(error);
}

uint32_t pgx_vg_get_error(void) {
    uint32_t e = pgx_v.error;
    pgx_v.error = 0;
    return e;
}

/* ------------------------------------------------------------------ matrices, row by row */
void pgx_v_mul(const float* a, const float* b, float* r) {
    float t[9];
    for (int i = 0; i < 9; i += 3) {
        const float x = a[i], y = a[i + 1], z = a[i + 2];
        t[i] = x * b[0] + y * b[3] + z * b[6];
        t[i + 1] = x * b[1] + y * b[4] + z * b[7];
        t[i + 2] = x * b[2] + y * b[5] + z * b[8];
    }

    pgx_i_copy9(r, t);
}

static const float identity[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};

static bool same9(const float* a, const float* b) {
    for (int i = 0; i < 9; i++)
        if (a[i] != b[i])
            return false;
    return true;
}

void pgx_v_total(const float* m, float* r) {
    if (!m)
        m = identity;
    if (pgx_v.has_global)
        pgx_v_mul(pgx_v.global, m, r);
    else
        pgx_i_copy9(r, m);
    pgx_i_copy9(pgx_v.last, r);

    if (!pgx_v.perspective) { /* the original library leaves it out */
        r[6] = r[7] = 0;
        r[8] = 1;
    }
}

static bool inverse(const float* m, float* r) {
    pgx_matrix3x3_t t;
    pgx_i_copy9(&t[0][0], m);
    if (pgx_mat3x3_invert(t))
        return false;

    pgx_i_copy9(r, &t[0][0]);

    return true;
}

static inline bool affine(const float* m) {
    return !((pgx_i_bits(m[6]) | pgx_i_bits(m[7])) << 1 | (pgx_i_bits(m[8]) ^ 0x3f800000u));
}

float pgx_v_scale(const float* m) {
    return pgx_i_sqrt(fabsf(m[0] * m[4] - m[1] * m[3]));
}

static float row_x(const float* m) {
    return m[1] == 0 ? fabsf(m[0]) : pgx_i_sqrt(m[0] * m[0] + m[1] * m[1]);
}

static float row_y(const float* m) {
    return m[3] == 0 ? fabsf(m[4]) : pgx_i_sqrt(m[3] * m[3] + m[4] * m[4]);
}

/* A pixel in the coordinates of the path. The original library does not divide by very small scales. */
PGX_INLINE float pixel_along(float row) {
    return row > 0.001f ? 1 / row : 1;
}

/* Is a line thin, that is, not wider than a pixel? The original library asks for the larger of both scales, and it
   lowers the alpha only if they are the same. Without vector unit the width before the matrix must not be more than 1
   either. */
static bool thin_line_width(const float* m, float width, float* alpha) {
    const float x = row_x(m), y = row_y(m), scale = pgx_i_maxf(x, y);
    *alpha = fabsf(x - y) <= 1e-5f * scale ? scale * width : 1;

    return scale * width <= 1;
}

/* Paths wider than one pixel before the matrix are never thin without vector unit, outlines of shapes are. */
bool pgx_v_thin(const float* m, float width, float* alpha) {
    if (pgx_v.lettering) {
        *alpha = width;
        return width <= 1;
    }

    if (!thin_line_width(m, width, alpha))
        return false;
    if (pgx_i_dev.vg || width <= 1)
        return true;

    *alpha = 1;

    return false;
}

typedef struct point_s {
    float x, y;
} point;

static inline point apply(const float* m, float x, float y) {
    point p = {m[0] * x + m[1] * y + m[2], m[3] * x + m[4] * y + m[5]};
    if (!affine(m)) {
        float w = pgx_i_maxf(m[6] * x + m[7] * y + m[8], 1e-4f); /* points behind the viewer are not cut exactly */
        p.x /= w;
        p.y /= w;
    }

    return p;
}

/* ------------------------------------------------------------------ reading a path */
typedef struct sink_s {
    void (*move)(point p);
    void (*line)(point p);
    void (*quad)(point a, point p);
    void (*cubic)(point a, point b, point p);
    void (*close)(void);
    void (*border)(point p);    /* lines and closings along the border of what can be drawn, without a stroke */
    void (*border_close)(void); /* both only for paths that get cut */
    void (*nowhere)(void);      /* only for areas: a path begins with a polygon without points */
    void (*blank)(void);        /* only for lines: a polyline without points */
    void (*extreme)(point p);   /* only for the box around a path: arcs give their outermost points instead of curves */
    void (*closed_twice)(point p); /* only for lines: closed there where no part is open */
} sink;

/* What closes a part of a path. It makes a difference for dashes. */
typedef enum closing_e {
    CLOSED_BY_CLOSE,
    CLOSED_BY_POLYGON,
    CLOSED_BY_BOTH
} closing_t;

static PGX_THREAD_LOCAL uint8_t closing;
/* Dashes end at an absolute MOVE only. Of other segments behind a closed part the original library takes no notice. */
static PGX_THREAD_LOCAL bool unnoticed;
static PGX_THREAD_LOCAL bool of_an_arc;   /* the curve that is drawn */
static PGX_THREAD_LOCAL bool arc_goes_on; /* and it is not its last one, so the next one connects smoothly */
static PGX_THREAD_LOCAL point arc_from;   /* the start of a piece that is not the first one, calculated anew */
static PGX_THREAD_LOCAL bool arc_again;   /* arc_from is valid */
static PGX_THREAD_LOCAL bool arc_runs;    /* and it is not its first one */
static PGX_THREAD_LOCAL const float* path_matrix;
static PGX_THREAD_LOCAL bool more_parts; /* another part of the path follows the one that is being closed */

/* The outermost points of an ellipse that lie on the arc from angle a0 over da. The curves that replace the arc reach a
   little further. */
static PGX_RARE void arc_extremes(const sink* k, const pgx_v_shape* s, point c, float rx, float ry, float co, float si,
                                  float a0, float da) {
    const float angle[2] = {atan2f(-si * ry, co * rx), atan2f(co * ry, si * rx)};
    const float wide = pgx_i_sqrt(rx * rx * (co * co) + ry * ry * (si * si)),
                high = pgx_i_sqrt(rx * rx * (si * si) + ry * ry * (co * co));
    const float across = (rx * rx - ry * ry) * co * si; /* the outermost points lie beside the axes if it is turned */
    const point reach[2] = {
        {wide, across / wide},
        {across / high, high},
    };
    const float full = 2 * PGX_PI;

    for (int i = 0; i < 4; i++) {
        const float sign = i & 2 ? -1.0f : 1.0f;
        float turn = angle[i & 1] + (i & 2 ? PGX_PI : 0) - a0;
        if (da < 0)
            turn = -turn;
        while (turn < 0)
            turn += full;
        while (turn >= full)
            turn -= full;
        if (turn > fabsf(da))
            continue;

        k->extreme(
            (point){(c.x + sign * reach[i & 1].x) * s->sx + s->ox, (c.y + sign * reach[i & 1].y) * s->sy + s->oy});
    }
}

/* Elliptical arc as cubic curves (the construction of the SVG specification, appendix B.2.4) */
static PGX_RARE void arc(const sink* k, const pgx_v_shape* s, point p, const float* d, point e, bool large,
                         bool sweep) {
#define OUT(X, Y)                                                                                                      \
    (point) {                                                                                                          \
        (X) * s->sx + s->ox, (Y) * s->sy + s->oy                                                                       \
    }

    const float radian = PGX_PI / 180, degree = 57.29578f;

    /* The original library turns the ellipse further if the matrix turns or mirrors: by the angle of the matrix, but
       with its radians taken for degrees. */
    float degrees = d[2];
    if (!k->extreme && !pgx_v.exact_paths)
        degrees += atan2f(path_matrix[3], path_matrix[0]);
    const float turned = degrees * radian;
    /* not exact at 90 degrees, on purpose */
    float rx = fabsf(d[0]), ry = fabsf(d[1]), co = cosf(turned), si = sinf(turned);
    if (rx <= 1e-5f || ry <= 1e-5f || (p.x == e.x && p.y == e.y)) {
        k->line(OUT(e.x, e.y));
        return;
    }

    /* Both ends in a space where the ellipse is a circle with the radius 1. Here and below the order of the
       calculations is that of the original library, as the last bit can decide about a pixel. */
    const point t0 = {co * p.x + si * p.y, co * p.y - si * p.x}, t1 = {co * e.x + si * e.y, co * e.y - si * e.x};
    point u0 = {t0.x / rx, t0.y / ry}, u1 = {t1.x / rx, t1.y / ry};
    float dx = u0.x - u1.x, dy = u0.y - u1.y, side = 1 / (dx * dx + dy * dy) - 0.25f;
    if (side < 0) { /* too far away from each other: the smallest ellipse that reaches both */
        const float grow = pgx_i_sqrt((dx * dx + dy * dy) * 0.25f);
        rx *= grow;
        ry *= grow;
        u0 = (point){t0.x / rx, t0.y / ry};
        u1 = (point){t1.x / rx, t1.y / ry};
        dx = u0.x - u1.x;
        dy = u0.y - u1.y;
        side = 0;
    }

    side = pgx_i_sqrt(side);

    const point half = {(u0.x + u1.x) * 0.5f, (u0.y + u1.y) * 0.5f}, aside = {dy * side, dx * side};
    point middle = {aside.x + half.x, half.y - aside.y};
    float a0 = atan2f(u0.y - middle.y, u0.x - middle.x) * degree,
          a1 = atan2f(u1.y - middle.y, u1.x - middle.x) * degree;
    const float between = a1 - a0;
    if (((between < 0 ? between + 360 : between) < 180) == (large == sweep)) { /* it is the other centre */
        middle = (point){half.x - aside.x, aside.y + half.y};
        a0 = atan2f(u0.y - middle.y, u0.x - middle.x) * degree;
        a1 = atan2f(u1.y - middle.y, u1.x - middle.x) * degree;
    }

    if (sweep && a0 > a1)
        a1 += 360;
    if (!sweep && a0 < a1)
        a0 += 360;
    if (!(fabsf(a1 - a0) < 1e3f)) { /* not a number */
        k->line(OUT(e.x, e.y));
        return;
    }

    const point wide = {rx * middle.x, ry * middle.y};
    const point centre = {co * wide.x - si * wide.y, si * wide.x + co * wide.y};
    if (k->extreme) {
        arc_extremes(k, s, centre, rx, ry, co, si, a0 * radian, (a1 - a0) * radian);
        k->line(OUT(e.x, e.y));
        return;
    }

    const float again = degrees / 180 * PGX_PI;
    if (again != turned) {
        co = cosf(again);
        si = sinf(again);
    }

    /* quarters from the start and the rest, each one turned from the angle 0 to its place */
    const float quarter_turn = sweep ? 90.0f : -90.0f;
    float from = a0 * radian;
    bool first = true;
    for (bool last = a0 == a1; !last;) {
        const float next = a0 + quarter_turn;
        last = sweep ? next >= a1 : next <= a1;
        a0 = last ? a1 : next;
        const float to = a0 * radian, angle = to - from, t = tanf(angle * 0.25f) * (4.0f / 3.0f);
        const float ca = cosf(angle), sa = sinf(angle), c0 = cosf(from), s0 = sinf(from);
        const point b = {t * sa + ca, sa - t * ca};
        const point u[3] = {{c0 - t * s0, t * c0 + s0},
                            {b.x * c0 - b.y * s0, b.x * s0 + b.y * c0},
                            {ca * c0 - sa * s0, ca * s0 + sa * c0}};
        point q[3];
        for (int i = 0; i < 3; i++) {
            const float x = u[i].x * rx, y = u[i].y * ry;
            q[i] = OUT(co * x - si * y + centre.x, si * x + co * y + centre.y);
        }

        if (last)
            q[2] = OUT(e.x, e.y);
        if (!first) {
            const float x = c0 * rx, y = s0 * ry;
            arc_from = OUT(co * x - si * y + centre.x, si * x + co * y + centre.y);
        }

        arc_again = !first;
        first = false;
        from = to;
        of_an_arc = true;
        arc_goes_on = !last;
        k->cubic(q[0], q[1], q[2]);
        of_an_arc = arc_goes_on = arc_again = false;
    }
#undef OUT
}

/* ---- paths that reach out of the range of the GPU */
/* With large coordinates enabled the original library puts such a path through its matrix and cuts it at a window. This
   does the same with the same pieces, as they decide about the pixels, but without writing the result to memory: it
   stands between the path and what draws it. Outside of the window the path runs along its border. */
#define CUT_DEPTH 10 /* so often is a curve halved */
#define CUT_BAND  50 /* curves that are completely that close to the border, or behind it, become lines */

static PGX_THREAD_LOCAL struct cutter_s {
    const float* matrix; /* 0: nothing is cut */
    const sink* to;
    bool due;        /* the shape is beyond the range, and that is allowed */
    float low, high; /* the window, the same in both directions */
    point at, start; /* not cut */
} cutter;

/* Without vector unit the original library forgets the matrix for a cut line that only became wider than one pixel by
   it. */
PGX_INLINE float cut_width(const float* m, float width) {
    const float scaled = width * pgx_i_maxf(row_x(m), row_y(m));

    return !pgx_i_dev.vg && !pgx_v.exact_thin && width <= 1 && scaled > 1 ? width : scaled;
}

/* The matrix of what is drawn: a path that gets cut is already in the coordinates of the target. */
PGX_INLINE const float* geometry(const float* m) {
    return cutter.matrix ? identity : m;
}

static bool nearly(float a, float b) {
    return fabsf(a - b) <= 1e-5f * pgx_i_minf(fabsf(a), fabsf(b));
}

static bool nearly_there(point a, point b) {
    return nearly(a.x, b.x) && nearly(a.y, b.y);
}

static bool in_window(point p) {
    return p.x >= cutter.low && p.y >= cutter.low && p.x <= cutter.high && p.y <= cutter.high;
}

static point into_window(point p) {
    return (point){pgx_i_minf(pgx_i_maxf(p.x, cutter.low), cutter.high),
                   pgx_i_minf(pgx_i_maxf(p.y, cutter.low), cutter.high)};
}

/* Where the line from p to q crosses the sides of the window: top, bottom, left, right. Not more than two points, and
   those right at the ends do not count. That check looks at the first point for all sides, as in the original library.
 */
static int window_sides(point p, point q, point x[2]) {
    const float lo = cutter.low, hi = cutter.high;
    const point from[4] = {{lo, lo}, {lo, hi}, {lo, lo}, {hi, lo}}, to[4] = {{hi, lo}, {hi, hi}, {lo, hi}, {hi, hi}};
    const point d = {q.x - p.x, q.y - p.y};
    int n = 0;

    for (int i = 0; i < 4 && n < 2; i++) {
        const point e = {to[i].x - from[i].x, to[i].y - from[i].y}, w = {p.x - from[i].x, p.y - from[i].y};
        const float det = -(e.x * d.y) + d.x * e.y;
        const float s = (-(d.y * w.x) + w.y * d.x) / det, t = (w.y * e.x - w.x * e.y) / det;
        if (!(s >= 0 && s <= 1 && t >= 0 && t <= 1))
            continue;

        const point c = {d.x * t + p.x, d.y * t + p.y};
        if (n == 1 && nearly_there(x[0], c))
            continue;

        x[n] = c;
        if (!nearly_there(p, x[0]) && !nearly_there(q, x[0]))
            n++;
    }

    return n;
}

typedef enum cut_end_e {
    CUT_LINE,
    CUT_CLOSE
} cut_end_t;

/* a line from p to q: what can be seen of it, and its way along the border */
static void cut_line(point p, point q, cut_end_t kind) {
    const sink* k = cutter.to;
    const bool from = in_window(p), to = in_window(q);
    point x[2] = {{0, 0}, {0, 0}};
    const point a = into_window(p), b = into_window(q);

    if (from && !to) {
        window_sides(p, q, x);
        k->line(x[0]);
    } else if (!from && to) {
        window_sides(p, q, x);
        k->border(x[0]);
    } else if (!from && window_sides(q, p, x) == 2) {
        const bool ahead = nearly(a.x, x[0].x) || nearly(a.y, x[0].y); /* at the side where the line comes from */
        k->border(x[ahead ? 0 : 1]);
        k->line(x[ahead ? 1 : 0]);
    } else if (!from && !nearly(a.x, b.x) && !nearly(a.y, b.y)) { /* around the corner that is closer to the line */
        const float dx = q.x - p.x, dy = q.y - p.y;
        const float u = (a.x - p.x) * dy - (b.y - p.y) * dx, v = (b.x - p.x) * dy - (a.y - p.y) * dx;
        k->border(fabsf(u) < fabsf(v) ? (point){a.x, b.y} : (point){b.x, a.y});
    }

    if (kind == CUT_CLOSE)
        (to ? k->close : k->border_close)();
    else if (to)
        k->line(q);
    else
        k->border(b);
}

static point halfway(point a, point b) {
    return (point){(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f};
}

/* Are all points of a curve that close to one side, or behind it? */
static bool beside_window(const point* p, int n) {
    const float lo = cutter.low + CUT_BAND, hi = cutter.high - CUT_BAND;
    bool left = true, right = true, above = true, below = true;
    for (int i = 0; i < n; i++) {
        left &= p[i].x < lo;
        right &= p[i].x > hi;
        above &= p[i].y < lo;
        below &= p[i].y > hi;
    }

    return left || right || above || below;
}

static void cut_quad_piece(point a, point c, point e, point end) {
    point rest[CUT_DEPTH][3], p[3] = {a, c, e};
    for (int depth = 0;;) {
        if (beside_window(p, 3)) {
            cut_line(p[0], p[2], CUT_LINE);
        } else if (depth == CUT_DEPTH || (in_window(p[0]) && in_window(p[1]) && in_window(p[2]))) {
            cutter.to->quad(p[1], p[2]);
        } else {
            /* The second half gets the end of the whole curve instead of its own. The original library does that too,
               and it makes a difference if there is more than one cut. */
            const point right = halfway(p[1], p[2]), left = halfway(p[0], p[1]), middle = halfway(left, right);
            rest[depth][0] = middle;
            rest[depth][1] = right;
            rest[depth][2] = end;
            depth++;
            p[1] = left;
            p[2] = middle;
            continue;
        }

        if (!depth)
            return;

        depth--;
        for (int i = 0; i < 3; i++)
            p[i] = rest[depth][i];
    }
}

static void cut_cubic_piece(point a, point b, point c, point e) {
    point rest[CUT_DEPTH][4], p[4] = {a, b, c, e};
    for (int depth = 0;;) {
        if (beside_window(p, 4)) {
            cut_line(p[0], p[3], CUT_LINE);
        } else if (depth == CUT_DEPTH || (in_window(p[0]) && in_window(p[1]) && in_window(p[2]) && in_window(p[3]))) {
            cutter.to->cubic(p[1], p[2], p[3]);
        } else {
            const point u = halfway(p[0], p[1]), v = halfway(p[1], p[2]), w = halfway(p[2], p[3]);
            const point uv = halfway(u, v), vw = halfway(v, w), middle = halfway(uv, vw);
            rest[depth][0] = middle;
            rest[depth][1] = vw;
            rest[depth][2] = w;
            rest[depth][3] = p[3];
            depth++;
            p[1] = u;
            p[2] = uv;
            p[3] = middle;
            continue;
        }

        if (!depth)
            return;

        depth--;
        for (int i = 0; i < 4; i++)
            p[i] = rest[depth][i];
    }
}

static point cut_apply(point p) {
    return apply(cutter.matrix, p.x, p.y);
}

static void cut_move(point p) {
    cutter.at = cutter.start = cut_apply(p);
    cutter.to->move(into_window(cutter.at));
}

static void cut_to(point p) {
    p = cut_apply(p);
    cut_line(cutter.at, p, CUT_LINE);
    cutter.at = p;
}

static void cut_quad(point a, point p) {
    a = cut_apply(a);
    p = cut_apply(p);
    cut_quad_piece(cutter.at, a, p, p);
    cutter.at = p;
}

static void cut_cubic(point a, point b, point p) {
    a = cut_apply(a);
    b = cut_apply(b);
    p = cut_apply(p);
    cut_cubic_piece(cutter.at, a, b, p);
    cutter.at = p;
}

/* A polygon ends with a line back to its start. Then it is not closed any more, and a stroke has caps there. */
static void cut_close(void) {
    const uint8_t by = closing;
    closing = CLOSED_BY_CLOSE;
    if (by != CLOSED_BY_POLYGON)
        cut_line(cutter.at, cutter.start, CUT_CLOSE);
    else if (cutter.at.x != cutter.start.x || cutter.at.y != cutter.start.y)
        cut_line(cutter.at, cutter.start, CUT_LINE);
    cutter.at = cutter.start;
}

static void cut_closed_twice(point p) {
    if (cutter.to->closed_twice)
        cutter.to->closed_twice(cut_apply(p));
}

static const sink cut_sink = {cut_move, cut_to, cut_quad, cut_cubic, cut_close, 0, 0, 0, 0, 0, cut_closed_twice};

static bool walk(const pgx_v_shape* s, const sink* k);

/* Is there something after segment i that is no MOVE? The original library takes a relative one for something else,
   but not after the cutter. */
PGX_INLINE bool followed(const pgx_v_shape* s, const sink* k, size_t i) {
    if (i + 1 >= s->ns)
        return false;

    return (k == &cut_sink ? s->seg[i + 1] & PGX_VG_PRIM_MASK : s->seg[i + 1]) != PGX_VG_PRIM_MOVE;
}

/* Is there nothing but polygons without points before segment i? */
static PGX_RARE bool nothing_before(const pgx_v_shape* s, size_t i) {
    for (size_t j = 0; j < i; j++) {
        if ((s->seg[j] & PGX_VG_PRIM_MASK) < PGX_VG_PRIM_POLYGON || s->data[j] >= 2)
            return false;
    }

    return true;
}

static PGX_RARE bool walk_cut(const pgx_v_shape* s, const sink* k) {
    cutter.to = k;
    return walk(s, &cut_sink);
}

/* false = the data ends too early or a segment is unknown */
static bool walk(const pgx_v_shape* s, const sink* k) {
    if (cutter.matrix && k != &cut_sink)
        return walk_cut(s, k);

    static const uint8_t need[12] = {0, 2, 2, 1, 1, 4, 6, 2, 4, 5, 1, 1};
    const float* d = s->data;
    size_t left = s->nd;
    point p = {0, 0}, start = p, c = p; /* end of the last segment, start of this part, last control point */
    /* curve: the last segment was one. Of which kind makes no difference to the original */
    bool open = false, curve = false;
#define OUT(q) (point){(q).x * s->sx + s->ox, (q).y * s->sy + s->oy}
#define PT(i)                                                                                                          \
    (point) {                                                                                                          \
        d[i] + r.x, d[(i) + 1] + r.y                                                                                   \
    }

    for (size_t i = 0; i < s->ns; i++) {
        if (s->seg[i] == PGX_VG_PRIM_LINE && open && left >= 2) { /* most of them */
            p = (point){d[0], d[1]};
            k->line(OUT(p));
            curve = false;
            d += 2;
            left -= 2;
            continue;
        }

        int g = s->seg[i] & PGX_VG_PRIM_MASK;
        if (g > (int)PGX_VG_PRIM_POLYLINE || left < need[g])
            return false;

        point r = {0, 0}, a, b, e;
        if (s->seg[i] & PGX_VG_REL)
            r = p;
        size_t used = need[g];
        /* Like in the original closing is just a line back to the start if the path goes on without a MOVE. */
        const int next = i + 1 < s->ns ? s->seg[i + 1] & PGX_VG_PRIM_MASK : PGX_VG_PRIM_MOVE;
        const bool goes_on = next != PGX_VG_PRIM_MOVE && next != PGX_VG_PRIM_CLOSE;
        if (g == PGX_VG_PRIM_CLOSE) {
            unnoticed = followed(s, k, i);
            if (open && goes_on)
                k->line(OUT(start));
            else if (open) {
                more_parts = next == PGX_VG_PRIM_MOVE && i + 1 < s->ns;
                if (i && (s->seg[i - 1] & PGX_VG_PRIM_MASK) == PGX_VG_PRIM_POLYGON)
                    closing = CLOSED_BY_BOTH;
                k->close();
                closing = CLOSED_BY_CLOSE;
            } else if (k->closed_twice) {
                k->closed_twice(OUT(start));
            }

            open = open && goes_on;
            p = start;
            curve = false;
            continue;
        }

        if (g == PGX_VG_PRIM_MOVE) {
            start = p = PT(0);
            unnoticed = k != &cut_sink && s->seg[i] & PGX_VG_REL;
            k->move(OUT(p));
            open = true;
            curve = false;
            d += 2;
            left -= 2;
            continue;
        }

        if (!open) {
            unnoticed = followed(s, k, i);
            start = p;
            k->move(OUT(p));
            open = true;
        }

        switch (g) {
        case PGX_VG_PRIM_LINE:
            p = PT(0);
            k->line(OUT(p));
            break;
        case PGX_VG_PRIM_HLINE:
            p.x = d[0] + r.x;
            k->line(OUT(p));
            break;
        case PGX_VG_PRIM_VLINE:
            p.y = d[0] + r.y;
            k->line(OUT(p));
            break;
        case PGX_VG_PRIM_BEZIER_QUAD:
        case PGX_VG_PRIM_BEZIER_SQUAD:
            if (g == PGX_VG_PRIM_BEZIER_QUAD) {
                a = PT(0);
                e = PT(2);
            } else {
                a = p;
                if (curve) {
                    a.x = 2 * p.x - c.x;
                    a.y = 2 * p.y - c.y;
                }

                e = PT(0);
            }

            k->quad(OUT(a), OUT(e));
            c = a;
            p = e;
            g = PGX_VG_PRIM_BEZIER_QUAD;
            break;
        case PGX_VG_PRIM_BEZIER_CUBIC:
        case PGX_VG_PRIM_BEZIER_SCUBIC:
            if (g == PGX_VG_PRIM_BEZIER_CUBIC) {
                a = PT(0);
                b = PT(2);
                e = PT(4);
            } else {
                a = p;
                if (curve) {
                    a.x = 2 * p.x - c.x;
                    a.y = 2 * p.y - c.y;
                }

                b = PT(0);
                e = PT(2);
            }

            k->cubic(OUT(a), OUT(b), OUT(e));
            c = b;
            p = e;
            g = PGX_VG_PRIM_BEZIER_CUBIC;
            break;
        case PGX_VG_PRIM_ARC:
            e = PT(3);
            arc(k, s, p, d, e, (s->seg[i] & PGX_VG_ARC_LARGE) != 0, (s->seg[i] & PGX_VG_ARC_CW) != 0);
            p = e;
            break;
        default: {
            unnoticed = followed(s, k, i);
            /* an odd count leaves out the last number, and a negative one is none, as in the original library */
            const size_t n = d[0] >= 2 ? (size_t)d[0] / 2 : 0;
            if (2 * n > left - 1)
                return false;

            used = 1 + 2 * n;
            if (n == 0 && k->nowhere && nothing_before(s, i)) {
                if (next != PGX_VG_PRIM_MOVE)
                    k->nowhere();
                break;
            }

            if (n == 0 && g == PGX_VG_PRIM_POLYLINE && k->blank)
                k->blank();

            for (size_t j = 0; j < n; j++) {
                p = PT(1 + 2 * j);
                if (s->seg[i] & PGX_VG_REL)
                    r = p;
                k->line(OUT(p));
            }

            if (g == PGX_VG_PRIM_POLYGON) {
                const bool there = p.x == start.x && p.y == start.y;
                p = start;
                open = goes_on || next == PGX_VG_PRIM_CLOSE;
                if (open) {
                    if (!there)
                        k->line(OUT(p));
                } else {
                    more_parts = i + 1 < s->ns;
                    closing = CLOSED_BY_POLYGON;
                    k->close();
                    closing = CLOSED_BY_CLOSE;
                }
            }

            break;
        }
        }

        curve = g == PGX_VG_PRIM_BEZIER_QUAD || g == PGX_VG_PRIM_BEZIER_CUBIC;
        d += used;
        left -= used;
    }
#undef OUT
#undef PT

    return true;
}

/* ------------------------------------------------------------------ the box around a path */
typedef struct extent_s {
    float box[4];
    float bad;  /* not 0 after a coordinate that is infinite or not a number */
    float x, y; /* end of the last segment */
} extent;

PGX_INLINE void copy_box(float* to, const float* from) {
    to[0] = from[0];
    to[1] = from[1];
    to[2] = from[2];
    to[3] = from[3];
}

PGX_INLINE void extend(extent* e, float x, float y) {
    e->bad += x * 0.0f + y * 0.0f;
    e->box[0] = pgx_i_minf(e->box[0], x);
    e->box[1] = pgx_i_minf(e->box[1], y);
    e->box[2] = pgx_i_maxf(e->box[2], x);
    e->box[3] = pgx_i_maxf(e->box[3], y);
}

static void extend_axis(float* low, float* high, float v) {
    *low = pgx_i_minf(*low, v);
    *high = pgx_i_maxf(*high, v);
}

/* Where a curve turns around, along one axis. A curve lies between its corners, so most need no calculation. */
static PGX_RARE void turn_quad(float* low, float* high, float a, float b, float c) {
    const float d = a - 2 * b + c, t = (a - b) / d;
    if (t > 0 && t < 1)
        extend_axis(low, high, (1 - t) * (1 - t) * a + 2 * (1 - t) * t * b + t * t * c);
}

static PGX_RARE void turn_cubic(float* low, float* high, float a, float b, float c, float d) {
    /* derivative / 3 = u t^2 + 2 v t + w */
    const float u = d - a + 3 * (b - c), v = a - 2 * b + c, w = b - a, q = v * v - u * w;
    if (!(q >= 0))
        return;

    const float r = pgx_i_sqrt(q), s = v >= 0 ? -v - r : -v + r;
    const float t[2] = {s / u, w / s};

    for (int i = 0; i < 2; i++) {
        const float k = t[i], l = 1 - k;
        if (k > 0 && k < 1)
            extend_axis(low, high, l * l * l * a + 3 * l * l * k * b + 3 * l * k * k * c + k * k * k * d);
    }
}

PGX_INLINE void extend_quad(extent* e, const float* d) {
    const float p[2] = {e->x, e->y};
    extend(e, d[2], d[3]);
    e->bad += d[0] * 0.0f + d[1] * 0.0f;

    for (int i = 0; i < 2; i++) {
        if (d[i] < e->box[i] || d[i] > e->box[i + 2])
            turn_quad(&e->box[i], &e->box[i + 2], p[i], d[i], d[i + 2]);
    }
}

PGX_INLINE void extend_cubic(extent* e, const float* d) {
    const float p[2] = {e->x, e->y};
    extend(e, d[4], d[5]);
    e->bad += d[0] * 0.0f + d[1] * 0.0f + d[2] * 0.0f + d[3] * 0.0f;

    for (int i = 0; i < 2; i++) {
        if (pgx_i_minf(d[i], d[i + 2]) < e->box[i] || pgx_i_maxf(d[i], d[i + 2]) > e->box[i + 2])
            turn_cubic(&e->box[i], &e->box[i + 2], p[i], d[i], d[i + 2], d[i + 4]);
    }
}

static PGX_THREAD_LOCAL extent bb;
static PGX_THREAD_LOCAL point part_start; /* where a CLOSE leads back to */

static void box_point(point p) {
    extend(&bb, p.x, p.y);
    bb.x = p.x;
    bb.y = p.y;
}

static void box_move(point p) {
    box_point(p);
    part_start = p;
}

static void box_quad(point a, point p) {
    const float d[4] = {a.x, a.y, p.x, p.y};
    extend_quad(&bb, d);
    bb.x = p.x;
    bb.y = p.y;
}

static void box_cubic(point a, point b, point p) {
    const float d[6] = {a.x, a.y, b.x, b.y, p.x, p.y};
    extend_cubic(&bb, d);
    bb.x = p.x;
    bb.y = p.y;
}

static void box_close(void) {
    bb.x = part_start.x;
    bb.y = part_start.y;
}

/* Relative and short segments for pgx_v_bounds(). Returns the count of values used, 0: none of these. */
static PGX_RARE size_t extend_other(extent* e, const float* d, size_t left, uint32_t segment, const float* control,
                                    point* start, point* next_control) {
    static const uint8_t need[9] = {0, 2, 2, 1, 1, 4, 6, 2, 4};
    const uint32_t kind = segment & PGX_VG_PRIM_MASK;
    if (kind == PGX_VG_PRIM_CLOSE || kind >= sizeof need || left < need[kind])
        return 0;

    const bool relative = (segment & PGX_VG_REL) != 0, smooth = kind >= PGX_VG_PRIM_BEZIER_SQUAD;
    const float rx = relative ? e->x : 0, ry = relative ? e->y : 0;
    float q[6];
    size_t n = 0;

    if (smooth) { /* the first control point mirrors the last one */
        q[n++] = control ? 2 * e->x - control[0] : e->x;
        q[n++] = control ? 2 * e->y - control[1] : e->y;
    }

    if (kind == PGX_VG_PRIM_HLINE) {
        q[n++] = d[0] + rx;
        q[n++] = e->y;
    } else if (kind == PGX_VG_PRIM_VLINE) {
        q[n++] = e->x;
        q[n++] = d[0] + ry;
    } else {
        for (size_t i = 0; i < need[kind]; i += 2) {
            q[n++] = d[i] + rx;
            q[n++] = d[i + 1] + ry;
        }
    }

    if (n == 2)
        extend(e, q[0], q[1]);
    else if (n == 4)
        extend_quad(e, q);
    else
        extend_cubic(e, q);
    e->x = q[n - 2];
    e->y = q[n - 1];
    if (kind == PGX_VG_PRIM_MOVE)
        *start = (point){e->x, e->y};
    if (n > 2)
        *next_control = (point){q[n - 4], q[n - 3]};

    return need[kind];
}

bool pgx_v_bounds(const pgx_v_shape* s, float box[4]) {
    static const sink k = {box_move, box_point, box_quad, box_cubic, box_close, box_point, box_close, 0, 0, box_point};
    extent e = {{1e30f, 1e30f, -1e30f, -1e30f}, 0, 0, 0};
    bool good = true;
    size_t i = 0;

    /* Nearly always all points are in the data as they are. */
    if (!cutter.matrix && s->ns && s->seg[0] == PGX_VG_PRIM_MOVE && s->sx == 1 && s->sy == 1 && s->ox == 0
        && s->oy == 0) {
        const float* d = s->data;
        const float* const end = d + s->nd;
        const float *first = d, *control = 0; /* start of this part; last control point, if there was a curve */
        point start, last;
        for (; i < s->ns; i++) {
            const uint32_t kind = s->seg[i];
            const size_t left = (size_t)(end - d);
            size_t used = 2;

            if (kind == PGX_VG_PRIM_CLOSE) {
                e.x = first[0];
                e.y = first[1];
                control = 0;
                continue;
            }

            if (kind <= PGX_VG_PRIM_LINE && left >= 2) {
                extend(&e, d[0], d[1]);
                control = 0;
                if (kind == PGX_VG_PRIM_MOVE)
                    first = d;
            } else if (kind == PGX_VG_PRIM_BEZIER_QUAD && left >= 4) {
                extend_quad(&e, d);
                control = d;
                used = 4;
            } else if (kind == PGX_VG_PRIM_BEZIER_CUBIC && left >= 6) {
                extend_cubic(&e, d);
                control = d + 2;
                used = 6;
            } else {
                used = extend_other(&e, d, left, kind, control, &start, &last);
                if (!used)
                    break;

                const uint32_t plain = kind & PGX_VG_PRIM_MASK;
                if (plain == PGX_VG_PRIM_MOVE)
                    first = &start.x;
                control = plain >= PGX_VG_PRIM_BEZIER_QUAD ? &last.x : 0;
                d += used;
                continue;
            }

            d += used;
            e.x = d[-2];
            e.y = d[-1];
        }
    }

    if (i < s->ns || !i) {
        bb = (extent){{1e30f, 1e30f, -1e30f, -1e30f}, 0, 0, 0};
        good = walk(s, &k);
        e = bb;
    }

    copy_box(box, e.box);

    return good && e.bad == 0;
}

/* ------------------------------------------------------------------ the shape being drawn */
static PGX_THREAD_LOCAL struct g_s {
    int box[4];  /* pixels to be painted */
    int clip[4]; /* the user's clip rectangle inside target and stencil */
    bool inside; /* the whole shape is visible */
    bool near;   /* not much of it is hidden, and nothing has to be cut: pieces need not be tested one by one */
    bool cut;    /* coordinates have to be cut at guard */
    float guard[4];
    float m[9];            /* of the shape being added */
    bool flat;             /* without perspective */
    bool turned;           /* a quad around the shape is much smaller than the box */
    bool framed;           /* paint the quad and nothing else */
    bool unclipped;        /* ignore the clip rectangle, see clip_ignored() */
    bool flattened;        /* the matrix makes nearly a line of everything, see pgx_v_box_misses() */
    float quad[8];         /* its corners */
    float side[4];         /* its sides from the middle, one pixel long when seen across: ux, uy, vx, vy */
    float tol;             /* largest distance of a chord, pixels */
    float fan[2];          /* centre of the triangles that make up a fill; if quick in the coordinates of the path */
    uint32_t fan_x, fan_y; /* the same as fixed point numbers */
    float centre[2];       /* without vector unit: what it was rounded from */
    bool matrix_on;        /* of the vertices, in the GPU */
    bool fan_moved;        /* the GPU has another one at the moment */
    bool fanless;          /* what will be drawn has no fan, or one with a centre of its own */
    bool lines;            /* only lines and curves of the GPU, one pixel wide */
    bool quick;            /* the GPU transforms the points and takes all edges and curves as they are */
    bool begun;            /* the next edge is the first after a move */
    bool fresh;            /* no corner of the last triangle can be used again */
    bool linked;           /* neighbours use the same program, so only one corner changes */
    bool odd;              /* which corner the next triangle replaces */
    int words;             /* address of the programs for the stencil */
    point p, start;        /* after the matrix */
    point s, first;        /* the same before it */
    bool open;
    uint32_t aa;
    uint32_t step[2]; /* CODEPTR for adding and subtracting */
    bool stroking;    /* the stencil takes coverages, painted one over the other */
    bool direct;      /* one program paints the triangles of a fill */
    /* even-odd rule without vector unit: every triangle inverts the stencil, which so holds the coverage */
    bool inverting;
    uint32_t lost, left;
    pgx_v_paint* reported; /* the paint that wanted a radial gradient without a unit for it */
    int gradient;
    /* direct drawing */
    extent* measured; /* the pieces of a cut shape are not drawn but measured */
} g;

static void take_matrix(const float* m) {
    pgx_i_copy9(g.m, m);
    path_matrix = g.m;
    g.flat = affine(m);
}

PGX_INLINE point moved(point v) {
    const float* m = g.m;
    return g.flat ? (point){m[0] * v.x + m[1] * v.y + m[2], m[3] * v.x + m[4] * v.y + m[5]} : apply(m, v.x, v.y);
}

static int chords(float dx, float dy, float k) {
    return pgx_i_min(1000, pgx_i_max(1, pgx_i_ceil(pgx_i_sqrt(k * pgx_i_len(dx, dy) / (8 * g.tol)))));
}

#define POLY(n, cmd, ...)                                                                                              \
    do {                                                                                                               \
        const float v_[2 * (n)] = {__VA_ARGS__};                                                                       \
        pgx_i_poly(v_, n, cmd);                                                                                        \
    } while (0)

/* Length by the well-known approximation of the reciprocal square root with one step of Newton's method, up to 0.2 %
   too small. Its error decides about the limit below as it does in the original library, and about the last bits of a
   gradient. */
PGX_INLINE float near_length(float x, float y) {
    const float q = x * x + y * y;
    const float r = pgx_i_float(0x5f3759dfu - (pgx_i_bits(q) >> 1));

    return q * r * (1.5f - 0.5f * q * r * r);
}

/* Fill without vector unit: the triangle between an edge and the centre of the fan, added or subtracted according to
   its direction. Where that triangle is so thin that the smoothing would reach beyond the ends of the edge, only the
   part beside the edge is smoothed. The limits, like the order of the corners and all the rest of a fill, are those of
   the original library, as the smallest difference is visible in the edges. */
static bool thin_spoke(point a, point b) {
    const float dx = fabsf(a.x - b.x), dy = fabsf(a.y - b.y);

    if (dx < 1 || dy < 1) {
        if (fabsf(a.x - g.centre[0]) < 1 || fabsf(b.x - g.centre[0]) < 1)
            return true;
    }

    const float la = near_length(a.x - g.centre[0], a.y - g.centre[1]);
    const float lb = near_length(b.x - g.centre[0], b.y - g.centre[1]);

    /* far away the error is larger than a pixel, and then it is not thin */
    return fabsf(near_length(dx, dy) - fabsf(la - lb)) < 1;
}

static void clip_range(bool across, int from, int to) {
    const int i = across ? 0 : 1;
    int r[4] = {g.clip[0], g.clip[1], g.clip[2], g.clip[3]};
    r[i] = pgx_i_min(pgx_i_max(r[i], from), r[i + 2]);
    r[i + 2] = pgx_i_max(r[i], pgx_i_min(r[i + 2], to));
    pgx_i_clip(r[0], r[1], r[2], r[3]);
}

/* Whether the triangle of centre, a and b runs backwards. Like the original library with 4 binary places: that decides
   for flat ones. */
static bool turns_back(point a, point b) {
    const int32_t x = pgx_i_floor(g.fan[0] * 16), y = pgx_i_floor(g.fan[1] * 16);
    const int32_t ax = pgx_i_floor(a.x * 16) - x, ay = pgx_i_floor(a.y * 16) - y;
    const int32_t bx = pgx_i_floor(b.x * 16) - x, by = pgx_i_floor(b.y * 16) - y;

    return (int64_t)ax * by < (int64_t)ay * bx;
}

static void spoke(point a, point b, bool thin, float limit) {
    const float dx = fabsf(a.x - b.x), dy = fabsf(a.y - b.y);
    const uint32_t cmd = PGX_DRAW_TRIANGLE | (g.aa & PGX_AA_E1);
    uint32_t* w = pgx_i_room(16);
    if (!w)
        return;

    if (g.fresh)
        w = pgx_i_vertex(w, 0, g.fan);
    if (g.linked) { /* neighbours share a corner, which so changes sides */
        if (g.fresh)
            w = pgx_i_vertex(w, g.odd ? 2 : 1, &a.x);
        w = pgx_i_vertex(w, g.odd ? 1 : 2, &b.x);
        g.odd = !g.odd;
    } else {
        if (!g.inverting && !g.direct)
            pgx_i_keep(&w, PGX_REG_CODEPTR, g.step[turns_back(a, b)]);
        w = pgx_i_vertex(w, 1, &a.x);
        w = pgx_i_vertex(w, 2, &b.x);
    }

    pgx_i_end(w);
    g.fresh = g.begun = false;

    if (!thin) {
        pgx_i_set(PGX_CMD_HOLD | PGX_REG_DRAW_CMD, cmd);
        return;
    }

    const bool across = dx > dy;
    const int i = across ? 0 : 1;
    const float p = across ? a.x : a.y, q = across ? b.x : b.y;
    const int from = pgx_i_floor(pgx_i_minf(p, q)), to = pgx_i_ceil(pgx_i_maxf(p, q) - limit);
    clip_range(across, from, to);
    pgx_i_set(PGX_CMD_HOLD | PGX_REG_DRAW_CMD, cmd);

    const int fan = pgx_i_floor(g.centre[i]);
    if (fan >= to || fan < from) {
        if (fan >= to)
            clip_range(across, to, pgx_i_ceil(g.centre[i]));
        else
            clip_range(across, fan, from);
        pgx_i_set(PGX_CMD_HOLD | PGX_REG_DRAW_CMD, PGX_DRAW_TRIANGLE);
    }

    pgx_i_clip(g.clip[0], g.clip[1], g.clip[2], g.clip[3]);
}

/* With the vector unit the GPU also transforms the points. They are in the list as they are in the path. */
#define FLOAT_X(n) (PGX_REG_VERTEX_X(n) + 0x200u)
#define FLOAT_Y(n) (PGX_REG_VERTEX_Y(n) + 0x200u)

PGX_INLINE uint32_t* float_vertex(uint32_t* w, int n, point p) {
    w[0] = FLOAT_X(n);
    w[1] = pgx_i_bits(p.x);
    w[2] = FLOAT_Y(n);
    w[3] = pgx_i_bits(p.y);
    return w + 4;
}

PGX_INLINE uint32_t* fan_back(uint32_t* w) {
    w[0] = PGX_REG_FAN_X;
    w[1] = g.fan_x;
    w[2] = PGX_REG_FAN_Y;
    w[3] = g.fan_y;
    g.fan_moved = false;
    return w + 4;
}

static void edge(point a, point b) {
    if (g.measured) {
        extend(g.measured, a.x, a.y);
        extend(g.measured, b.x, b.y);
        return;
    }

    if (g.cut && a.x == b.x && a.y == b.y)
        return; /* both ends were moved into the same corner */

    if (!pgx_i_dev.vg) {
        spoke(a, b, thin_spoke(a, b), g.linked && !g.begun ? 0.01f : 0);
        return;
    }

    if (g.fan_moved) { /* by quick_curve() */
        uint32_t* w = pgx_i_room(4);
        if (!w)
            return;

        pgx_i_end(fan_back(w));
    }

    POLY(2, PGX_DRAW_FAN_EDGE | g.aa, a.x, a.y, b.x, b.y);
}

static point clamped(point p) {
    p.x = pgx_i_minf(pgx_i_maxf(p.x, g.guard[0]), g.guard[2]);
    p.y = pgx_i_minf(pgx_i_maxf(p.y, g.guard[1]), g.guard[3]);
    return p;
}

/* An edge that leaves the guard rectangle is moved onto its border there. As this maps the plane continuously onto the
   rectangle, closed outlines stay closed, and the winding numbers inside do not change. */
static PGX_RARE void cut_edge(point a, point b) {
    if (!g.cut) {
        edge(a, b);
        return;
    }

    if (a.x >= g.guard[0] && a.x <= g.guard[2] && a.y >= g.guard[1] && a.y <= g.guard[3] && b.x >= g.guard[0]
        && b.x <= g.guard[2] && b.y >= g.guard[1] && b.y <= g.guard[3]) {
        edge(a, b);
        return;
    }

    if ((a.x < g.guard[0] && b.x < g.guard[0]) || (a.y < g.guard[1] && b.y < g.guard[1])
        || (a.x > g.guard[2] && b.x > g.guard[2]) || (a.y > g.guard[3] && b.y > g.guard[3])) {
        edge(clamped(a), clamped(b)); /* along the border */
        return;
    }

    float t[6] = {0};
    int n = 1;
    for (int i = 0; i < 4; i++) {
        float p = i & 1 ? a.y : a.x, q = i & 1 ? b.y : b.x, c = g.guard[i];
        if ((p < c) != (q < c)) {
            float v = (c - p) / (q - p);
            int j = n++;
            while (j > 1 && t[j - 1] > v) {
                t[j] = t[j - 1];
                j--;
            }

            t[j] = v;
        }
    }

    t[n] = 1;
    point u = clamped(a);
    for (int i = 1; i <= n; i++) {
        point v = clamped(i == n ? b : (point){a.x + t[i] * (b.x - a.x), a.y + t[i] * (b.y - a.y)});
        edge(u, v);
        u = v;
    }
}

PGX_INLINE void quick_edge(point p) {
    uint32_t* w = pgx_i_room(14);
    if (!w)
        return;

    if (g.fan_moved)
        w = fan_back(w);
    w = float_vertex(w, 0, g.p);
    w = float_vertex(w, 1, p);
    w[0] = PGX_CMD_HOLD | PGX_REG_DRAW_CMD;
    w[1] = PGX_DRAW_FAN_EDGE | g.aa;
    pgx_i_end(w + 2);
}

static void fill_close(void) {
    if (g.open && (g.p.x != g.start.x || g.p.y != g.start.y)) {
        if (g.quick)
            quick_edge(g.start);
        else
            cut_edge(g.p, g.start);
    }

    g.p = g.start;
    g.s = g.first;
    g.open = false;
}

static void fill_move(point p) {
    fill_close();
    g.p = g.start = g.quick ? p : moved(p);
    g.s = g.first = p;
    g.open = g.begun = g.fresh = true;
    g.odd = false;
}

/* Then the original library has not put the start through the matrix, and the first line comes from the corner of the
   target. */
static void fill_nowhere(void) {
    if (!g.quick)
        g.p = (point){0, 0};
}

static void fill_line(point p) {
    if (g.quick) {
        quick_edge(p);
        g.p = p;
        return;
    }

    const point q = moved(p);
    cut_edge(g.p, q);
    g.p = q;
    g.s = p;
}

/* Chords of a curve: it is halved until its middle is close to that of the chord, but at least once. */
#define CLOSE_ENOUGH 0.125f
#define DEEPEST      8

PGX_INLINE point middle(point a, point b) {
    return (point){0.5f * (a.x + b.x), 0.5f * (a.y + b.y)};
}

static void halve_quad(point a, point b, point e, int depth) {
    const point ab = middle(a, b), be = middle(b, e), c = middle(a, e);
    /* rounded like that in the original library */
    const point m = {0.25f * (a.x + 2 * b.x + e.x), 0.25f * (a.y + 2 * b.y + e.y)};
    const float dx = m.x - c.x, dy = m.y - c.y;

    /* A quarter of the distance remains after each step. The two last pieces are drawn in the same way. */
    if (depth == DEEPEST - 1 || dx * dx + dy * dy <= 16 * 0.25f * CLOSE_ENOUGH) {
        const bool thin = thin_spoke(a, m) || thin_spoke(m, e);
        spoke(a, m, thin, 0.01f);
        spoke(m, e, thin, 0.01f);
        return;
    }

    halve_quad(a, ab, m, depth + 1);
    halve_quad(m, be, e, depth + 1);
}

static void halve_cubic(point a, point b, point c, point e, int depth) {
    const point ab = middle(a, b), bc = middle(b, c), ce = middle(c, e), l = middle(ab, bc), r = middle(bc, ce),
                m = middle(l, r), d = middle(a, e);
    const float dx = m.x - d.x, dy = m.y - d.y;

    if (depth && (depth == DEEPEST || dx * dx + dy * dy <= CLOSE_ENOUGH)) {
        spoke(a, e, thin_spoke(a, e), 0);
        return;
    }

    halve_cubic(a, ab, l, m, depth + 1);
    halve_cubic(m, r, ce, e, depth + 1);
}

static void quick_curve(const point* p, int n, uint32_t cmd);
static void plain_cubic(const point* p);

/* A curve inside the guard rectangle goes to the GPU or becomes chords. One outside is halved until its parts are
   inside or on one side of the rectangle, where only the ends matter. */
static void curve(const point* p, int depth) {
    if (g.cut) {
        const float band = 50; /* the original library no longer follows a curve that is so close to the border */
        int in = 0;
        bool beyond = false;
        for (int i = 0; i < 4; i++) {
            const float c = g.guard[i], near = i < 2 ? c + band : c - band;
            int out = 0, close = 0;
            for (int j = 0; j < 4; j++) {
                const float q = i & 1 ? p[j].y : p[j].x;
                out += i < 2 ? q < c : q > c;
                close += i < 2 ? q < near : q > near;
            }

            beyond |= close == 4;
            in += !out;
        }

        if (in < 4 && beyond) {
            cut_edge(p[0], p[3]);
            return;
        }

        if (in < 4 && depth < 12) {
#define MIDDLE(a, b)                                                                                                   \
    { 0.5f * ((a).x + (b).x), 0.5f * ((a).y + (b).y) }
            const point a = MIDDLE(p[0], p[1]), b = MIDDLE(p[1], p[2]), c = MIDDLE(p[2], p[3]), d = MIDDLE(a, b),
                        e = MIDDLE(b, c), f = MIDDLE(d, e);
#undef MIDDLE
            const point l[4] = {p[0], a, d, f}, r[4] = {f, e, c, p[3]};
            curve(l, depth + 1);
            curve(r, depth + 1);
            return;
        }

        if (in == 4 && g.measured) {
            const float d[6] = {p[1].x, p[1].y, p[2].x, p[2].y, p[3].x, p[3].y};
            extend(g.measured, p[0].x, p[0].y);
            g.measured->x = p[0].x;
            g.measured->y = p[0].y;
            extend_cubic(g.measured, d);
        } else if (in < 4) {
            cut_edge(p[0], p[3]);
        } else if (pgx_i_dev.vg) {
            g.p = p[0];
            quick_curve(p + 1, 3, PGX_DRAW_FAN_CUBIC);
        } else {
            plain_cubic(p);
        }

        return;
    }

    const int n = pgx_i_max(chords(p[0].x - 2 * p[1].x + p[2].x, p[0].y - 2 * p[1].y + p[2].y, 6),
                            chords(p[1].x - 2 * p[2].x + p[3].x, p[1].y - 2 * p[2].y + p[3].y, 6));
    const float step = 1 / (float)n;
    point a = p[0];
    for (int i = 1; i <= n; i++) {
        const float t = (float)i * step, u = 1 - t, k0 = u * u * u, k1 = 3 * u * u * t, k2 = 3 * u * t * t,
                    k3 = t * t * t;
        const point v = i == n ? p[3]
                               : (point){k0 * p[0].x + k1 * p[1].x + k2 * p[2].x + k3 * p[3].x,
                                         k0 * p[0].y + k1 * p[1].y + k2 * p[2].y + k3 * p[3].y};
        cut_edge(a, v);
        a = v;
    }
}

/* With perspective the points of a curve are not those of the curve through the transformed control points. */
static PGX_RARE void curve_in_perspective(const point* s, const point* p) {
    const int n = pgx_i_max(4, 2
                                   * pgx_i_max(chords(p[0].x - 2 * p[1].x + p[2].x, p[0].y - 2 * p[1].y + p[2].y, 6),
                                               chords(p[1].x - 2 * p[2].x + p[3].x, p[1].y - 2 * p[2].y + p[3].y, 6)));
    point a = p[0];
    for (int i = 1; i <= n; i++) {
        const float t = (float)i / (float)n, u = 1 - t, k0 = u * u * u, k1 = 3 * u * u * t, k2 = 3 * u * t * t,
                    k3 = t * t * t;
        const point v = i == n ? p[3]
                               : apply(g.m, k0 * s[0].x + k1 * s[1].x + k2 * s[2].x + k3 * s[3].x,
                                       k0 * s[0].y + k1 * s[1].y + k2 * s[2].y + k3 * s[3].y);
        cut_edge(a, v);
        a = v;
    }
}

/* The GPU covers the area between a curve and the centre with many long triangles. It is faster to fill only the area
   between the curve and its chord like that, with the centre at the start of the curve, and to add one triangle between
   chord and centre. */
static void quick_curve(const point* p, int n, uint32_t cmd) /* p: from the second point on */
{
    const point e = p[n - 1];
    uint32_t* w = pgx_i_room(36);
    if (!w)
        return;

    if (of_an_arc) { /* arcs are seen from the centre, like in the original library */
        if (g.fan_moved)
            w = fan_back(w);
        w = float_vertex(w, 0, g.p);
        for (int i = 0; i < n; i++)
            w = float_vertex(w, i + 1, p[i]);
        w[0] = PGX_CMD_HOLD | PGX_REG_DRAW_CMD;
        w[1] = cmd | g.aa;
        pgx_i_end(w + 2);
        g.p = e;
        return;
    }

    w[0] = PGX_REG_FAN_X + 0x21cu; /* as floating point numbers */
    w[1] = pgx_i_bits(g.p.x);
    w[2] = PGX_REG_FAN_Y + 0x204u;
    w[3] = pgx_i_bits(g.p.y);
    w = float_vertex(w + 4, 0, g.p);
    w = float_vertex(w, 1, e);
    w[0] = PGX_REG_VERTEX_X(2);
    w[1] = g.fan_x;
    w[2] = PGX_REG_VERTEX_Y(2);
    w[3] = g.fan_y;
    w[4] = PGX_CMD_HOLD | PGX_REG_DRAW_CMD;
    w[5] = PGX_DRAW_TRIANGLE | g.aa;
    w += 6;

    for (int i = 0; i < n; i++)
        w = float_vertex(w, i + 1, p[i]);
    w[0] = PGX_CMD_HOLD | PGX_REG_DRAW_CMD;
    w[1] = cmd | g.aa;
    pgx_i_end(w + 2);

    g.fan_moved = true;
    g.p = e;
}

/* Without vector unit, too, only the area between a curve and its chord is made of smooth triangles, seen from the
   start of the curve. */
static point fan_to_start(point a) {
    const point old = {g.fan[0], g.fan[1]};
    g.fan[0] = a.x;
    g.fan[1] = a.y;
    g.centre[0] = a.x + 0.5f;
    g.centre[1] = a.y + 0.5f;
    g.fresh = true;

    return old;
}

static void fan_to_centre(point old, point a, point e) {
    g.fan[0] = old.x;
    g.fan[1] = old.y;
    g.centre[0] = old.x + 0.5f; /* and no longer as it was before, like in the original library */
    g.centre[1] = old.y + 0.5f;
    pgx_i_set(PGX_REG_CODEPTR, g.step[turns_back(a, e)]);
    POLY(3, PGX_DRAW_TRIANGLE, g.fan[0], g.fan[1], a.x, a.y, e.x, e.y);
}

/* The original library sees all pieces of an arc from the start of the arc and adds the triangle between the chord of
   the whole arc and the centre after the last one. */
static PGX_RARE void arc_piece(point centre, point a, point e) {
    static PGX_THREAD_LOCAL point start;

    if (arc_runs)
        fan_to_centre(start, a, e);
    else
        start = a;

    arc_runs = arc_goes_on;
    if (arc_goes_on) {
        g.fan[0] = centre.x;
        g.fan[1] = centre.y;
    } else {
        fan_to_centre(centre, start, e);
    }
}

/* without vector unit */
static void plain_cubic(const point* p) {
    if (g.inverting) {
        g.linked = false;
        halve_cubic(p[0], p[1], p[2], p[3], 0);
        g.linked = g.odd = true;
        return;
    }

    const point f = fan_to_start(p[0]);
    halve_cubic(p[0], p[1], p[2], p[3], 0);
    if (of_an_arc && (arc_goes_on || arc_runs))
        arc_piece(f, p[0], p[3]);
    else
        fan_to_centre(f, p[0], p[3]);
}

static void fill_cubic(point a, point b, point e) {
    if (arc_again) {
        g.s = arc_from;
        g.p = g.quick ? arc_from : moved(arc_from);
    }

    if (g.quick) {
        const point p[3] = {a, b, e};
        quick_curve(p, 3, PGX_DRAW_FAN_CUBIC);
        return;
    }

    const point p[4] = {g.p, moved(a), moved(b), moved(e)}, s[4] = {g.s, a, b, e};
    if (!g.flat)
        curve_in_perspective(s, p);
    else if (g.cut || pgx_i_dev.vg)
        curve(p, 0);
    else
        plain_cubic(p);
    g.p = p[3];
    g.s = e;
}

static void fill_quad(point a, point e) {
    if (g.quick) {
        const point p[2] = {a, e};
        quick_curve(p, 2, PGX_DRAW_FAN_QUADRATIC);
        return;
    }

    if (g.flat && !g.cut && !pgx_i_dev.vg) {
        const point b = moved(a), q = moved(e);
        if (g.inverting) {
            if (g.begun)
                g.odd = true;
            halve_quad(g.p, b, q, 0);
        } else {
            const point f = fan_to_start(g.p);
            pgx_i_set(PGX_REG_CODEPTR, g.step[turns_back(b, q)]); /* it bends to one side only */
            g.linked = g.odd = true;
            halve_quad(g.p, b, q, 0);
            g.linked = false;
            fan_to_centre(f, g.p, q);
        }

        g.p = q;
        g.s = e;
        return;
    }

    /* as a cubic curve */
    const point s = g.s;
    const float k = 1.0f / 3;
    fill_cubic((point){(s.x + 2 * a.x) * k, (s.y + 2 * a.y) * k}, (point){(e.x + 2 * a.x) * k, (e.y + 2 * a.y) * k}, e);
}

/* Rectangle without a look at the state of the user */
static void fill_box(int x0, int y0, int x1, int y1, uint32_t cmd) {
    uint32_t* p = pgx_i_room(6);
    if (!p)
        return;

    pgx_i_put(&p, PGX_REG_STARTXY, pgx_i_yx(x0, y0));
    pgx_i_put(&p, PGX_REG_ENDXY, pgx_i_yx(x1, y1));
    pgx_i_put(&p, PGX_CMD_HOLD | PGX_REG_DRAW_CMD, PGX_DRAW_RECT | cmd);
    pgx_i_end(p);
}

/* ------------------------------------------------------------------ gradients */
/* Colour table: q->size pixels in a row, drawn by the GPU in the order of the command list. So a gradient may be
   changed while the GPU still draws with its old colours. Its division and its rounding are those of the original
   library: pixel i belongs to the position i / (size - 1), whereas the paint later looks up position * size. */
static int buffer_of(int size) {
    return size <= 64 ? 0 : size <= 256 ? 1 : size <= 1024 ? 2 : 3;
}

static bool table_buffer(pgx_v_grad* q) {
    static const int most[4] = {64, 256, 1024, PGX_V_GRAD_MOST};
    const int k = buffer_of(q->size);
    pgx_buffer_t* bo = &q->bos[k]; /* kept until the gradient is destroyed: older lists may still use it */

    if (!bo->base_virt) {
        *bo = pgx_buffer_create(4 * most[k] + (pgx_i_dev.radial ? 0 : 1024));
        if (!bo->base_virt) {
            pgx_v_error(PGX_VG_ERR_BAD_BUFFER);
            return false;
        }

        pgx_buffer_flush(bo); /* nothing in the data cache may be written over the table later */
        q->changed = true;
    }

    q->bo = *bo;
    pgx_v.lut = bo;

    return true;
}

static uint32_t packed(const float* c) {
    return pgx_rgba((unsigned char)c[0], (unsigned char)c[1], (unsigned char)c[2], (unsigned char)c[3]);
}

static void one_colour(int x0, int x1, const float* c) {
    pgx_i_set(PGX_REG_DRAW_COLOR, packed(c));
    fill_box(x0, 0, x1, 1, 0);
}

/* The colours from pixel x0 to x1, a at the first one, slope per pixel */
static void slope_box(int x0, int x1, const float* a, const float* slope) {
    uint32_t* w = pgx_i_room(24);
    if (!w)
        return;

    for (int c = 0; c < 4; c++) {
        pgx_i_put(&w, PGX_REG_GRAD_START(c), (uint32_t)(int32_t)(a[c] * 65536 + 0.5f));
        pgx_i_put(&w, PGX_REG_GRAD_DX(c), (uint32_t)(int32_t)(slope[c] * 65536 + 0.5f));
        pgx_i_put(&w, PGX_REG_GRAD_DY(c), 0);
    }

    pgx_i_end(w);
    fill_box(x0, 0, x1, 1, PGX_DRAW_GRADIENT);
}

/* the colour of pixel x between the stops i and i + 1 */
static void colour_at(const pgx_v_grad* q, int i, int x, float* c) {
    const float *a = &q->col[i].r, *b = &q->col[i + 1].r;
    const float part = ((float)x / (float)(q->size - 1) - q->pos[i]) / (q->pos[i + 1] - q->pos[i]);

    for (int k = 0; k < 4; k++)
        c[k] = a[k] + (b[k] - a[k]) * part;
}

/* Each stop between two pixels: the pixel before it still belongs to the part before it, and nothing is calculated
   beyond it. */
static void accurate_parts(const pgx_v_grad* q) {
    const int last = q->size - 1;
    const bool exact = q->way == PGX_V_GRAD_EXACT;
    int x = exact ? pgx_i_max(1, pgx_i_min(last, pgx_i_ceil(q->pos[0] * (float)last))) : 1;
    float c[4], slope[4];

    one_colour(0, x, &q->col[0].r);
    for (int i = 0; i + 1 < q->n; i++) {
        if (exact && !(q->pos[i + 1] > q->pos[i]))
            continue;

        const float to = q->pos[i + 1] * (float)last;
        const int end = pgx_i_min((int)to, last);
        if (end < x)
            continue;

        if (end > x) {
            colour_at(q, i, x, c);
            for (int k = 0; k < 4; k++)
                slope[k] = ((&q->col[i + 1].r)[k] - c[k]) / (to - (float)x);
            if (end == x + 1)
                one_colour(x, end, c);
            else
                slope_box(x, end, c, slope);
        }

        if (end < last) {
            colour_at(q, i, end, c);
            one_colour(end, end + 1, c);
        }

        x = end + 1;
    }

    one_colour(pgx_i_min(x, last), last + 1, &q->col[q->n - 1].r);
}

/* One pixel of raw_parts(), between the stops i and i + 1 */
static void raw_pixel(const pgx_v_grad* q, int i, int x) {
    const int n = q->n;
    const float at = (float)x / (float)(q->size - 1);
    if (x < 0 || x >= q->size)
        return;

    if (at <= q->pos[i]) {
        one_colour(x, x + 1, &q->col[i].r);
        return;
    }

    while (i < n - 1 && !(at >= q->pos[i] && at <= q->pos[i + 1]))
        i++;
    if (at >= q->pos[n - 1] || i == n - 1) {
        one_colour(x, x + 1, &q->col[n - 1].r);
        return;
    }

    float c[4];
    colour_at(q, i, x, c);
    one_colour(x, x + 1, c);
}

/* If the stops do not go from 0 to 1, the original library works with stops that it does not have. Hence pixels at the
   stops are wrong, and those behind the last one keep what was in the table before. */
static PGX_RARE void raw_parts(const pgx_v_grad* q) {
    const int last = q->size - 1;
    int x = 0;

    one_colour(0, 1, &q->col[0].r);
    for (int i = 0; i + 1 < q->n; i++) {
        const float to = q->pos[i + 1] * (float)last;
        const int before = x;
        x = (int)to;
        if (x == before)
            continue;

        if (x == before + 2)
            raw_pixel(q, i, x - 1);
        else if (x > before + 2) {
            const int from = before + 1;
            float c[4], slope[4];
            colour_at(q, i, from, c);
            for (int k = 0; k < 4; k++)
                slope[k] = to == (float)from ? 0 : ((&q->col[i + 1].r)[k] - c[k]) / (to - (float)from);
            slope_box(from, x, c, slope);
        }

        raw_pixel(q, i, x);
    }
}

static PGX_RARE void grey_parts(const pgx_v_grad* q) {
    static const float black[4] = {0, 0, 0, 255};
    const float step = 255 / (float)q->size, slope[4] = {step, step, step, 0};
    slope_box(0, q->size, black, slope);
}

/* The part between the stops i - 1 and i for quick_parts(): colour of its first pixel, slope per pixel. Only the first
   stop can be below 0. */
static void quick_part(const pgx_v_grad* q, int i, float* start, float* slope) {
    const float *a = &q->col[i - 1].r, *b = &q->col[i].r, steps = (float)(q->size - 1);
    const float from = q->pos[i - 1] * steps, length = q->pos[i] * steps - from;
    const float skip = (float)(from < 0 ? (int)(from + 0.5f) : pgx_i_ceil(from)) - from;

    for (int c = 0; c < 4; c++) {
        slope[c] = (b[c] - a[c]) / length;
        start[c] = a[c] + slope[c] * skip;
    }
}

static void quick_parts(const pgx_v_grad* q) {
    static const float none[4] = {0, 0, 0, 0};
    const float n = (float)q->size;
    const float* left = &q->col[0].r;
    float start[4], slope[4];
    int x = 0;

    /* before the first stop, between two, behind the last; a single stop at the start is only written to both ends */
    for (int i = q->way == PGX_V_GRAD_ENDS ? 2 : 0; i <= q->n; i++) {
        const int end = i == q->n ? q->size : pgx_i_min(q->size, (int)(q->pos[i] * n));
        if (end <= x)
            continue;

        if (i == 0 || i == q->n)
            slope_box(x, end, &q->col[i ? i - 1 : 0].r, none);
        else {
            quick_part(q, i, start, slope);
            slope_box(q->pos[i - 1] < 0 ? (int)(q->pos[i - 1] * n) : x, end, start, slope);
        }

        x = end;
    }

    /* The original library leaves everything before the start transparent if the second stop is at 0, too. */
    if (q->pos[0] == 0 && (q->n == 1 || q->pos[1] == 0))
        left = none;
    else if (q->pos[0] < 0 && q->n > 1) {
        quick_part(q, 1, start, slope);
        left = start;
    }

    one_colour(0, 1, left);
    one_colour(q->size - 1, q->size, &q->col[q->n - 1].r);
}

/* A second table for the radial gradient without radial unit: a texel (v, v, v, v) used as coordinate finds entry (v &
   15) << 4 | v >> 4 of 256. As 16 x 16 pixels that is the first table with rows and columns exchanged. */
static void table_for_lookups(const pgx_v_grad* q, const pgx_i_tex* t) {
    static const pgx_word copy = {LO_OUT, HI_END | HI_R0};
    const float f = (float)(q->size - 1) / 256;
    const float turn[9] = {16 * f, f, 0.5f - 8 * f, 0, 0, 0.5f, 0, 0, 1}; /* pixel (x, y) reads (16 x + y) * f */
    const pgx_i_tex d = {t->base + 4 * (uint32_t)q->size, PGX_RGBA8888, 0, 16, 16, 64};

    pgx_i_tex_regs(0, &d);
    pgx_i_tex_regs(1, t);
    pgx_i_set(PGX_REG_CLIPMAX, pgx_i_yx(16, 16));
    pgx_i_matrix(turn);
    pgx_i_code(CODE(pgx_i_program(&copy, 1)) | CODE_PRELOAD(1, 0, 0));
    fill_box(0, 0, 16, 16, 0);
}

/* lookups: the second table is needed as well */
static PGX_RARE bool table(pgx_v_grad* q, bool lookups) {
    if (!q->n) {
        pgx_v_error(PGX_VG_ERR_INVALID_GRAD_STOPS);
        return false;
    }

    if (!table_buffer(q))
        return false;

    /* every list draws its own table, as an older one may never be run */
    if (!q->changed && q->epoch == pgx_i.epoch && (q->lookups || !lookups))
        return true;

    static const pgx_word out = {LO_OUT, HI_END | HI_R0};
    const pgx_i_tex t = {(uint32_t)q->bo.base_phys, PGX_RGBA8888, 0, q->size, 1, 4 * q->size};
    pgx_i_tex_regs(0, &t);
    pgx_i_clip(0, 0, q->size, 1);
    pgx_i_set(PGX_REG_ROP, 1);
    pgx_i_code(CODE(pgx_i_program(&out, 1)));
    if (q->way == PGX_V_GRAD_ACCURATE || q->way == PGX_V_GRAD_EXACT)
        accurate_parts(q);
    else if (q->way == PGX_V_GRAD_RAW)
        raw_parts(q);
    else if (q->way == PGX_V_GRAD_GREY)
        grey_parts(q);
    else
        quick_parts(q);
    if (lookups)
        table_for_lookups(q, &t);

    q->lookups = lookups;
    q->changed = false;
    q->epoch = pgx_i.epoch;
    pgx_i_tex_regs(0, &pgx_i.tex[0]);
    pgx_i_clip(g.clip[0], g.clip[1], g.clip[2], g.clip[3]);
    g.lost |= LOST | PGX_LOST_GRAD;

    return true;
}

static void drop(pgx_buffer_t* bo) {
    if (bo->base_virt)
        pgx_buffer_destroy(bo);
    memset(bo, 0, sizeof *bo);
}

#define DIST 128

static PGX_RARE bool distances(void) {
    if (pgx_v.dist.base_virt)
        return true;

    pgx_v.dist = pgx_buffer_create(DIST * DIST);
    uint8_t* p = pgx_buffer_map(&pgx_v.dist);
    if (!pgx_v.dist.base_virt || !p) {
        drop(&pgx_v.dist);
        pgx_v_error(PGX_VG_ERR_BAD_BUFFER);
        return false;
    }

    for (int y = 0; y < DIST; y++)
        for (int x = 0; x < DIST; x++) {
            float d =
                pgx_i_len((float)x - 0.5f * (DIST - 1), (float)y - 0.5f * (DIST - 1)) / (0.5f * DIST - 2) * 256 - 0.5f;
            p[y * DIST + x] = (uint8_t)(d < 0 ? 0 : d > 255 ? 255 : d + 0.5f);
        }
    pgx_buffer_flush(&pgx_v.dist);
    pgx_buffer_unmap(&pgx_v.dist);

    return true;
}

/* Without vector unit: coverage for each value of the stencil, min(|s - 0x80| * 16, 255), read as a palette;
   hence the order, see table() */
static PGX_RARE bool coverages(void) {
    if (pgx_v.cover.base_virt)
        return true;

    pgx_v.cover = pgx_buffer_create(256);
    uint8_t* p = pgx_buffer_map(&pgx_v.cover);
    if (!pgx_v.cover.base_virt || !p) {
        drop(&pgx_v.cover);
        return false;
    } /* then by calculation */
    for (int i = 0; i < 256; i++)
        p[(i & 15) << 4 | i >> 4] = (uint8_t)pgx_i_min(16 * (i < 128 ? 128 - i : i - 128), 255);
    pgx_buffer_flush(&pgx_v.cover);
    pgx_buffer_unmap(&pgx_v.cover);

    return true;
}

static void bind_coverages(void) {
    const pgx_i_tex t = {(uint32_t)pgx_v.cover.base_phys, PGX_A8, PGX_FILTER_PS | PGX_TEX_REPEAT, 256, 1, 256};
    pgx_i_tex_regs(2, &t);
}

/* ------------------------------------------------------------------ paint */
typedef struct painting_s {
    bool texel, lookup; /* r0 comes from texture 1; and is an index into texture 2 */
    bool premultiply;
    bool lerp;      /* the program blends, then mixes the result with the target according to the coverage */
    bool modulate;  /* multiply alpha by that of the constant */
    bool sectors;   /* conical */
    bool keyed;     /* leave out texels of the colour C2 */
    uint32_t color; /* for the constant: opacity in alpha if texel */
    uint32_t fill;  /* DRAW_COLOR if not texel */
    uint32_t rop;
    int fs, fd;
} painting;

static uint32_t scale_alpha(uint32_t c, float a) {
    if (a == 1)
        return c;

    return (uint32_t)pgx_i_round((float)(c >> 24) * a) << 24 | (c & 0xffffffu);
}

static uint32_t scale_rgb(uint32_t c) {
    const uint32_t a = c >> 24;
    if (a == 255)
        return c;

    uint32_t r = c & 0xff000000u;

    for (int i = 0; i < 24; i += 8)
        r |= (c >> i & 255) * a / 255 << i;

    return r;
}

/* The headers of the original library allow only SRC_PREMULT for vector graphics, but it does not check that. Without
   stencil the others act like in pgx_set_blend(), behind it only the colour keys do. */
#define TARGET_KEYS (PGX_BLOP_DST_CKEY | PGX_BLOP_DST_CKEY_NEG)
#define OPERATIONS  (PGX_BLOP_MASK & ~(PGX_BLOP_SRC_PREMULT | TARGET_KEYS))

static PGX_THREAD_LOCAL const float* ring_paint; /* matrix of the paint of a ring, if not that of the shape */

/* where the paint is. The original library uses the last row of the matrices here, though not for the shape. */
static void paint_matrix(const pgx_v_paint* q, const float* m, float* r) {
    if (q->locked) {
        pgx_i_copy9(r, ring_paint ? ring_paint : m);
        for (int i = 6; i < 9; i++)
            r[i] = pgx_v.last[i];
    } else
        pgx_i_copy9(r, pgx_v.has_global ? pgx_v.global : identity);
}

static bool opaque(const pgx_v_paint* q, float alpha) {
    if (alpha * q->opacity < 0.999f)
        return false;
    if (q->type == PGX_VG_PAINT_COLOR || q->plain)
        return q->color >> 24 == 255 && alpha * q->opacity >= 1;
    if (q->type == PGX_VG_PAINT_TEXTURE)
        return false;
    if (q->type != PGX_VG_PAINT_GRAD_LINEAR && (q->wrap & PGX_TEX_MIRROR) == PGX_TEX_BORDER)
        return false;

    if (q->grad->way == PGX_V_GRAD_ENDS)
        return false;

    for (int i = 0; i < q->grad->n; i++)
        if (q->grad->col[i].a < 254.5f)
            return false;

    return true;
}

static uint32_t scale_all(uint32_t c, float k) {
    uint32_t r = 0;
    for (int i = 0; i < 32; i += 8)
        r |= (uint32_t)((float)(c >> i & 255) * k) << i;

    return r;
}

/* Everything a paint needs except the program. m: matrix of the path including the global one */
static bool paint(const pgx_v_paint* q, const float* m, float alpha, painting* p) {
    *p = (painting){.texel = false};
    uint32_t mode = pgx_v.blend;
    p->fs = (int)(mode & 15);
    p->fd = (int)(mode >> 8 & 15);
    if ((p->fs == PGX_BF_ONE || p->fs == PGX_BF_SRCALPHA) && (p->fd == PGX_BF_ZERO || p->fd == PGX_BF_INVSRCALPHA)
        && opaque(q, alpha)) {
        p->fs = PGX_BF_ONE; /* the same result, and coverage only has to scale the source */
        p->fd = PGX_BF_INVSRCALPHA;
    }

    p->rop = (uint32_t)(p->fs | p->fd << 8);
    p->lerp = p->fs != PGX_BF_ONE || p->fd != PGX_BF_INVSRCALPHA;
    p->premultiply = (mode & PGX_BLOP_SRC_PREMULT) != 0;

    const float op = pgx_i_minf(1, q->opacity * alpha);
    if (!(op > 0))
        return false;

    if (q->type == PGX_VG_PAINT_COLOR || q->plain) {
        p->fill = scale_alpha(q->color, pgx_i_minf(1, q->opacity));
        if (alpha < 1) {
            /* of a thin line; the program multiplies by the lower alpha once more */
            p->fill = scale_all(q->plain && p->premultiply ? scale_rgb(p->fill) : q->color, alpha);
            if (q->opacity < 1)
                p->fill = (p->fill & 0xffffffu) | (scale_alpha(q->color, op) & 0xff000000u);
        } else if (p->premultiply) {
            p->fill = scale_rgb(p->fill);
            p->premultiply = false;
        }

        return true;
    }

    p->texel = true;
    p->color = (uint32_t)pgx_i_round(255 * op) * 0x01010101u;
    p->modulate = p->color != 0xffffffffu;
    float inv[9], t[9] = {0, 0, 0, 0, 0, 0.5f, 0, 0, 1};
    paint_matrix(q, m, inv);
    if (!inverse(inv, inv)) {
        pgx_v_error(PGX_VG_ERR_NON_INVERTIBLE_MATRIX);
        return false;
    }

    if (q->type == PGX_VG_PAINT_TEXTURE) {
        const pgx_img_obj_t* a = q->indices ? q->indices : q->tex;
        if (!a) {
            pgx_v_error(PGX_VG_ERR_BAD_HANDLE);
            return false;
        }

        pgx_i_tex x = {(uint32_t)a->bo.base_phys, a->format, a->sampling_mode, a->w, a->h, a->stride};
        if (x.stride < 0)
            x.stride = pgx_stride_size(a->format, a->sampling_mode, a->w);
        if (q->indices) {
            pgx_i_tex c = {(uint32_t)q->tex->bo.base_phys,         q->tex->format, PGX_TEX_REPEAT, 256, 1,
                           pgx_stride_size(q->tex->format, 0, 256)};
            x.mode &= ~PGX_FILTER_BL;
            p->lookup = true;
            pgx_i_tex_regs(2, &c);
        }

        pgx_i_set(PGX_REG_TEX_COLOR, pgx_i.tex_color); /* a->color is not used by the original library either */
        pgx_i_tex_regs(1, &x);
        if (!pgx_i.keep_state)
            pgx_i.tex[1] = x; /* like in the original library */
        if (!inverse(q->tm, t)) {
            pgx_v_error(PGX_VG_ERR_NON_INVERTIBLE_MATRIX);
            return false;
        }
    } else {
        const pgx_v_grad* c = q->grad;
        const float n = (float)c->size;
        pgx_i_tex x = {(uint32_t)c->bo.base_phys, PGX_RGBA8888, q->wrap | PGX_FILTER_BL, c->size, 1, 4 * c->size};
        if (q->type == PGX_VG_PAINT_GRAD_CONICAL)
            p->sectors = true;
        else if (q->type == PGX_VG_PAINT_GRAD_LINEAR) {
            /* only here in the original */
            if ((x.mode & PGX_TEX_MIRROR) == PGX_TEX_BORDER)
                x.mode &= ~(uint32_t)PGX_TEX_BORDER;
            const float dx = q->g[2] - q->g[0], dy = q->g[3] - q->g[1];
            if (dx != 0 || dy != 0) {
                const float l = near_length(dx, dy), k = n / l, co = dx / l, si = dy / l;
                t[0] = co * k;
                t[1] = si * k;
                t[2] = -(co * q->g[0] + si * q->g[1]) * k;
                t[3] = -t[1]; /* the second coordinate matters for operations that read a stencil, also later ones */
                t[4] = t[0];
                t[5] = t[2];
            } else
                t[2] = n - 0.5f; /* no length: the last colour, as in SVG */
        } else if (pgx_i_dev.radial) {
            x = (pgx_i_tex){x.base, PGX_RGBA8888, q->wrap | PGX_FILTER_BL | PGX_TEX_RADIAL, 1, c->size, 4};
            if (fabsf(q->g[2]) > 1e-5f && fabsf(q->g[3]) > 1e-5f) { /* otherwise only the last colour */
                t[0] = -n / q->g[2];
                t[2] = -t[0] * q->g[0];
                t[4] = -n / q->g[3];
                t[5] = -t[4] * q->g[1];
            } else {
                t[2] = n - 0.5f;
                t[5] = 0;
            }
        } else {
            const float k = 0.5f * DIST - 2, rx = pgx_i_maxf(q->g[2], 1e-6f), ry = pgx_i_maxf(q->g[3], 1e-6f);
            const pgx_i_tex e = {x.base + 4 * (uint32_t)c->size, PGX_RGBA8888, PGX_TEX_REPEAT, 256, 1, 1024};
            t[0] = k / rx;
            t[2] = 0.5f * DIST - t[0] * q->g[0];
            t[4] = k / ry;
            t[5] = 0.5f * DIST - t[4] * q->g[1];
            pgx_i_tex_regs(2, &e);
            x = (pgx_i_tex){(uint32_t)pgx_v.dist.base_phys, PGX_L8, PGX_FILTER_BL, DIST, DIST, DIST};
            p->lookup = true;
        }

        pgx_i_tex_regs(1, &x);
        if (!pgx_i.keep_state)
            pgx_i.tex[1] = x; /* like in the original library */
    }

    if (!p->sectors) {
        pgx_v_mul(t, inv, t);
        pgx_i_matrix(t);
    }

    return true;
}

/* ------------------------------------------------------------------ programs that paint */
typedef struct program_s {
    pgx_word w[24];
    int n;
} program;

static void put(program* p, uint32_t lo, uint32_t hi) {
    p->w[p->n].lo = lo;
    p->w[p->n].hi = hi;
    p->n++;
}

/* Leave out pixels whose alpha of register r is 0, compared with C0. Without them the GPU need not read and write the
   target. */
#define LO_COMPARE      0x00300000u
#define LO_SOURCE_KEY   (6u << 17 | 1u << 20) /* keep if C2 != r0 */
#define LO_NOT_EMPTY(r) (4u << 17 | 1u << 20 | (uint32_t)(r) << 22 | 1u << 25)

enum operation_e {
    A_COPY = 1,
    A_MAD = 2,
    A_MUL = 3,
    C_MAD = 1,
    C_B = 2
};

static void run_program(program* p, uint32_t code, int unit) {
    pgx_word* w = &p->w[p->n - 1];
    w->lo = (w->lo & LO_COMPARE ? w->lo & 0x7ffe0000u : LO_IDLE) | 2 | (uint32_t)unit << 7;
    w->hi |= HI_END;
    pgx_i_code(code | CODE(pgx_i_program(p->w, p->n)));
}

/* Without vector unit: the program makes r0 = coverage in r, g, b (r, g, b, a for the non-zero rule) out of the stencil
   value that it finds there. A texel read into r3 is ready after the first word. C2 = 0x80, C3 = 0x20. */
static void coverage_words(program* p, uint8_t rule, bool texel, bool lookup, bool target) {
    put(p, texel ? LO_READ_R(1, 1, 3) : LO_IDLE, 0x120c8018u);  /* r2 = r0 - C2 */
    put(p, lookup ? LO_READ_R(2, 3, 3) : LO_IDLE, 0x10082418u); /* r0 = C2 - r0 */
    put(p, LO_IDLE, 0x10008018u);                               /* r0 = |stencil - 0x80| */
    int first = p->n;
    if (rule == PGX_VG_FILL_EVEN_ODD) { /* distance to the next multiple of 32 */
        put(p, LO_IDLE, 0x110bf012u);   /* r1 = 31 */
        put(p, LO_IDLE, 0x10004009u);   /* r0 = r0 & r1 */
        put(p, LO_IDLE, 0x11082618u);   /* r1 = C3 - r0 */
        put(p, LO_IDLE, 0x0000081cu);   /* r0 = min(r0, r1) */
    }

    for (int i = 0; i < 4; i++)
        put(p, LO_IDLE, 0x10000018u); /* r0 = r0 + r0 */
    if (target)
        p->w[first].lo = LO_READ_XY(0, 2); /* r2 = target */
}

/* out = (source * fs + target * fd) * coverage + target * (1 - coverage). source and coverage: registers; the target is
   in r2. r1 is free if the source is in r3, else r3. */
static void mix_words(program* p, const painting* q, int source, int coverage) {
    const int target = 2, spare = source == 3 ? 1 : 3;
    const bool no_source = q->fs == PGX_BF_ZERO;
    int fc, fa, sum = source;

    if (no_source && q->fd == PGX_BF_ZERO) {
        put(p, LO_IDLE, HI(C_MAD, target, coverage, 3, ZERO, 0, A_MAD, target, 4 + coverage, ZERO, 0));
        return;
    }

    if (!no_source && q->fs != PGX_BF_ONE) {
        pgx_i_factor((uint32_t)q->fs, source, target, &fc, &fa);
        put(p, LO_IDLE, HI(C_MAD, source, fc & 15, fc >> 4, ZERO, spare, A_MAD, source, fa, ZERO, spare));
        sum = spare;
    }

    if (q->fd != PGX_BF_ZERO) {
        const int add = no_source ? ZERO : sum;
        pgx_i_factor((uint32_t)q->fd, source, target, &fc, &fa);
        put(p, LO_IDLE, HI(C_MAD, target, fc & 15, fc >> 4, add, spare, A_MAD, target, fa, add, spare));
        sum = spare;
    }

    put(p, LO_IDLE, HI(C_MAD, sum, coverage, 1, ZERO, spare, A_MAD, sum, coverage, ZERO, spare));
    put(p, LO_IDLE, HI(C_MAD, target, coverage, 3, spare, 0, A_MAD, target, 4 + coverage, spare, 0));
}

/* Program for the paint. how: 0 no coverage, 1 alpha of texture 3, 2 stencil without vector unit, 3 the same with the
   table of coverages. false = one program cannot do it */
static bool paint_program(const painting* q, uint8_t rule, int how) {
    if (how == 1 && !q->texel && !q->lerp) { /* most frequent: a colour times the coverage */
        static const pgx_word w[1] = {{LO_NOT_EMPTY(1) | 2, HI_END | HI(C_MAD, 0, 1, 1, ZERO, 0, A_MUL, 0, 0, 1, 0)}};
        pgx_i_set(PGX_REG_ROP, q->rop);
        pgx_i_code(CODE_PRELOAD(3, 1, 1) | CODE(pgx_i_program(w, 1)));
        return true;
    }

    program p;
    p.n = 0;
    uint32_t code = 0;
    int T = 0, K = 1; /* texel or colour, coverage */
    const uint32_t modulate = q->modulate ? HI(0, 0, 0, 0, 0, 0, A_MUL, 0, 0, 5, 0) : 0;
    if (how == 0) {
        if (!q->texel) {
            put(&p, LO_IDLE, q->premultiply ? HI(C_MAD, 0, 0, 1, ZERO, 0, A_COPY, 0, 0, 0, 0) : HI_R0);
            run_program(&p, 0, 0);
            pgx_i_set(PGX_REG_ROP, q->rop);
            return true;
        }

        code = CODE_PRELOAD(1, 0, 0);
        if (q->lookup)
            put(&p, LO_READ_R(2, 0, 0), 0);
        if (q->premultiply)
            put(&p, LO_IDLE | (q->keyed ? LO_SOURCE_KEY : 0), HI(C_MAD, 0, 0, 1, ZERO, 0, A_COPY, 0, 0, 0, 0));
        /* The original library multiplies the colour by the opacity as well, but not behind the stencil. */
        put(&p, LO_IDLE, modulate ? HI(C_MAD, 0, 1, 4, ZERO, 0, A_MUL, 0, 12, 0, 0) : HI_R0);
        run_program(&p, code, 0);
        pgx_i_set(PGX_REG_ROP, q->rop);
        return true;
    }

    if (how == 2) {
        if (!q->texel || modulate)
            return false; /* the constants are in use, or no register is left for the colour */

        T = 3;
        K = 0;
        code = CODE_PRELOAD(3, 1, 0);
        coverage_words(&p, rule, true, q->lookup, q->lerp);
        if (!q->lerp) {
            put(&p, LO_IDLE,
                HI(C_MAD, 3, q->premultiply ? 3 : 1, q->premultiply ? 1 : 7, ZERO, 3, A_COPY, 0, 10, 5, 0));
        } else {
            put(&p, LO_IDLE, HI(q->premultiply ? C_MAD : 0, 3, 3, 1, ZERO, 3, A_COPY, 0, 10, 5, 0));
        }
    } else {
        if (q->texel) {
            code = CODE_PRELOAD(1, 0, 0);
            /* A word may calculate while it reads something else, but not with what it reads. */
            const uint32_t premultiply = q->premultiply ? HI(C_MAD, 0, 0, 1, ZERO, 0, 0, 0, 0, 0, 0) : 0;
            uint32_t todo[2];
            int n = 0, i = 0;
            if (modulate && !q->lerp)
                todo[n++] = modulate; /* the original library forgets the opacity otherwise */
            if (premultiply)
                todo[n++] = premultiply;
            if (q->lookup)
                put(&p, LO_READ_R(2, 0, 0), 0);
            put(&p, LO_READ_XY(3, 1) | (q->keyed ? LO_SOURCE_KEY : 0), i < n ? todo[i++] : 0);
            if (how == 3)
                put(&p, LO_READ_R(2, 1, 1), i < n ? todo[i++] : 0);
            if (q->lerp)
                put(&p, LO_READ_XY(0, 2), i < n ? todo[i++] : 0);
            while (i < n)
                put(&p, LO_IDLE, todo[i++]);
        } else {
            code = CODE_PRELOAD(3, 1, 1);
            if (how == 3)
                put(&p, LO_READ_R(2, 1, 1), 0);
            if (q->lerp)
                put(&p, LO_READ_XY(0, 2), 0);
        }
    }

    if (q->lerp)
        mix_words(&p, q, T, K);
    else
        put(&p, how == 2 ? LO_IDLE : LO_NOT_EMPTY(K), HI(C_MAD, T, K, 1, ZERO, 0, A_MUL, 0, T, K, 0));

    if (p.n > pgx_i_dev.words)
        return false;
    if (how == 1 && p.n == 2)
        pgx_i_busy(p.w, p.n);
    run_program(&p, code, 0);
    pgx_i_set(PGX_REG_ROP, q->lerp ? 1u : q->rop);

    return true;
}

/* ------------------------------------------------------------------ from the stencil to the picture */
/* bind it as texture 3 */
static void bind_stencil(uint32_t format) {
    uint32_t* p = pgx_i_room(6);
    if (!p)
        return;

    pgx_i_keep(&p, PGX_REG_TEX_BASE(3), (uint32_t)pgx_v.stencil.base_phys);
    pgx_i_keep(&p, PGX_REG_TEX_BASE(3) + 4, format << 24 | (uint32_t)pgx_v.w);
    pgx_i_keep(&p, PGX_REG_TEX_BASE(3) + 8, pgx_i_yx(pgx_v.w, pgx_v.h));
    pgx_i_end(p);
}

static pgx_i_tex stencil(uint32_t format) {
    return (pgx_i_tex){(uint32_t)pgx_v.stencil.base_phys, format, 0, pgx_v.w, pgx_v.h, pgx_v.w};
}

/* the quad around a turned shape, everywhere larger by a number of pixels */
static void fill_quad_around(float larger, float scale_x) {
    float v[8];
    for (int i = 0; i < 4; i++) {
        const float a = i == 0 || i == 3 ? -larger : larger, b = i < 2 ? -larger : larger;
        v[2 * i] = (g.quad[2 * i] + a * g.side[0] + b * g.side[2]) * scale_x;
        v[2 * i + 1] = g.quad[2 * i + 1] + a * g.side[1] + b * g.side[3];
    }

    pgx_i_poly(v, 4, PGX_DRAW_QUAD);
}

static void place(float* q, int n, uint32_t smooth);

static void draw_box(void) {
    if (g.framed) {
        float v[8];
        pgx_i_copy(v, g.quad, sizeof v);
        place(v, 4, 0);
        return;
    }

    if (g.turned) {
        fill_quad_around(1.5f, 1);
        return;
    }

    fill_box(g.box[0], g.box[1], g.box[2], g.box[3], 0);
}

static void constants(uint32_t c1) {
    uint32_t* p = pgx_i_room(8);
    if (!p)
        return;

    pgx_i_keep(&p, PGX_REG_CONST(0), 0);
    pgx_i_keep(&p, PGX_REG_CONST(1), c1);
    if (!pgx_i_dev.vg) {
        pgx_i_keep(&p, PGX_REG_CONST(2), 0x80808080u);
        pgx_i_keep(&p, PGX_REG_CONST(3), 0x20202020u);
    }

    pgx_i_end(p);
}

/* The conical gradient of the original library: in each quadrant the colour follows y / (x + y) instead of the angle,
   which is up to 4 degrees off. The centre is where it has been set, whatever the matrices, and the quadrants overlap
   or leave gaps of a pixel if it lies between two pixels. */
static void quadrant_matrix(const pgx_v_paint* q, int i) {
    /* position = (a * |x| + b * |y|) / (|x| + |y|) from the centre, half a pixel to the right */
    const float n = (float)q->grad->size, cx = q->g[0], cy = q->g[1];
    const float sx = i == 0 || i == 3 ? 1 : -1, sy = i < 2 ? 1 : -1;
    const float a = sx * (i == 0 ? 0 : i == 3 ? 1 : 0.5f), b = sy * (i < 2 ? 0.25f : 0.75f);
    const float c = -(sx * cx + sy * cy);
    const float t[9] = {a * n + 0.5f * sx, b * n + 0.5f * sy, -(a * cx + b * cy) * n + 0.5f * c, 0, 0, 0, sx, sy, c};
    pgx_i_matrix(t);
}

static void draw_quadrants(const pgx_v_paint* q, void (*part)(void)) {
    const float cx = q->g[0], cy = q->g[1];
    const int w = (pgx_v.w + 3) & ~3, h = (pgx_v.h + 3) & ~3;
    const int x = pgx_i_max(0, (int)cx), y = pgx_i_max(0, (int)cy);
    const int area[4][4] = {{x, y, w, h}, {0, y, x, h}, {0, 0, x, y}, {x, 0, w, y}};

    for (int i = 0; i < 4; i++) {
        const int *r = area[i], x0 = pgx_i_max(r[0], g.clip[0]), y0 = pgx_i_max(r[1], g.clip[1]);
        const int x1 = pgx_i_min(r[2], g.clip[2]), y1 = pgx_i_min(r[3], g.clip[3]);
        if (x0 >= x1 || y0 >= y1)
            continue;

        const int old[4] = {g.clip[0], g.clip[1], g.clip[2], g.clip[3]}, now[4] = {x0, y0, x1, y1};
        pgx_i_copy(g.clip, now, sizeof now);
        pgx_i_clip(x0, y0, x1, y1);
        quadrant_matrix(q, i);
        part();
        pgx_i_copy(g.clip, old, sizeof old);
    }

    pgx_i_clip(g.clip[0], g.clip[1], g.clip[2], g.clip[3]);
}

/* The exact conical gradient consists of triangles around the centre. Inside each of them the colour depends on the
   tangent of the angle to its middle line, which a matrix with perspective gives; for 8 triangles it differs from the
   angle by 0.45 degrees at most. */
static PGX_RARE void draw_sectors(const pgx_v_paint* q, const float* m) {
    enum count_e {
        N = 8
    };

    const float n = (float)(q->grad->size - 1), o = 0.5f;
    float base[9], inv[9], r = 1;
    paint_matrix(q, m, base);
    if (!inverse(base, inv))
        return;

    for (int i = 0; i < 4; i++) { /* corner of the box that is farthest from the centre */
        point p = apply(inv, (float)g.box[i & 1 ? 2 : 0], (float)g.box[i & 2 ? 3 : 1]);
        r = pgx_i_maxf(r, pgx_i_len(p.x - q->g[0], p.y - q->g[1]));
    }

    r *= 1.09f;                                /* chords of 45 degrees run inside the circle */
    const float k = n / (2 * N) / 0.41421356f; /* tan(half) */
    pgx_i_clip(g.box[0], g.box[1], g.box[2], g.box[3]);
    float P[3], Q[3]; /* position from the centre as functions of the pixel */
    for (int j = 0; j < 3; j++) {
        P[j] = inv[j] - q->g[0] * inv[6 + j];
        Q[j] = inv[3 + j] - q->g[1] * inv[6 + j];
    }

    const point c = apply(base, q->g[0], q->g[1]);
    point a = {0, 0};
    /* inner borders a little beside round angles, so that no centre of a pixel lies exactly on one and gets lost */
    /* 0.013; middle of the first triangle */
    float x = 0.99991550f, y = 0.01299963f, co = 0.92387953f, si = 0.38268343f;
    const float s = 0.70710678f; /* turn by 45 degrees */
    for (int i = 0; i <= N; i++) {
        const point b = i % N ? apply(base, q->g[0] + r * x, q->g[1] + r * y) : apply(base, q->g[0] + r, q->g[1]);
        if (i) {
            float x0 = pgx_i_minf(c.x, pgx_i_minf(a.x, b.x)), x1 = pgx_i_maxf(c.x, pgx_i_maxf(a.x, b.x)),
                  y0 = pgx_i_minf(c.y, pgx_i_minf(a.y, b.y)), y1 = pgx_i_maxf(c.y, pgx_i_maxf(a.y, b.y));
            if (x0 < (float)g.box[2] && x1 > (float)g.box[0] && y0 < (float)g.box[3] && y1 > (float)g.box[1]) {
                const float v = o + n * ((float)i - 0.5f) / N;
                float t[9]; /* (v + k * tan, 0.5) */
                for (int j = 0; j < 3; j++) {
                    const float along = co * P[j] + si * Q[j], across = co * Q[j] - si * P[j];
                    t[j] = v * along + k * across;
                    t[3 + j] = 0.5f * along;
                    t[6 + j] = along;
                }

                pgx_i_matrix(t);
                POLY(3, PGX_DRAW_TRIANGLE, c.x, c.y, a.x, a.y, b.x, b.y);
            }

            const float z = (co - si) * s;
            si = (co + si) * s;
            co = z;
        }

        const float z = (x - y) * s;
        y = (x + y) * s;
        x = z;
        a = b;
    }

    g.lost |= PGX_LOST_CLIP;
}

/* The stencil becomes an image of the coverage, multiplied by the mask if there is one */
static PGX_RARE void convert(uint8_t rule, const pgx_img_obj_t* mask) {
    program p;
    p.n = 0;
    const bool done = g.inverting || g.stroking;                   /* the stencil is the coverage already */
    const bool multiply = mask && done;                            /* by the blend unit */
    pgx_i_tex s = stencil(mask && pgx_i_dev.vg ? PGX_A8 : PGX_L8); /* only the vector unit's core can write A8 */
    pgx_i_tex_regs(0, &s);
    if (mask) {
        pgx_i_tex t = {(uint32_t)mask->bo.base_phys, mask->format, PGX_TEX_BORDER, mask->w, mask->h, mask->stride};
        if (t.stride < 0)
            t.stride = pgx_stride_size(mask->format, mask->sampling_mode, mask->w);
        const float m[9] = {1, 0, -pgx_v.mask_x, 0, 1, -pgx_v.mask_y, 0, 0, 1};
        pgx_i_tex_regs(1, &t);
        pgx_i_set(PGX_REG_TEX_COLOR, 0); /* outside: nothing */
        if (!pgx_i.keep_state)
            pgx_i.tex_color = 0; /* like in the original library */
        pgx_i_matrix(m);
    }

    pgx_i_set(PGX_REG_ROP, multiply ? PGX_BL_DST_IN : 1);
    if (multiply) {
        put(&p, LO_IDLE, HI_R0);
        run_program(&p, CODE_PRELOAD(1, 0, 0), 0);
        draw_box();
        pgx_i_tex_regs(0, &pgx_i.tex[0]);
        return;
    }

    if (done)
        pgx_i_tex_regs(3, &s); /* and has to arrive in r, g, b */
    if (pgx_i_dev.vg) {
        put(&p, LO_READ_XY(3, 1), 0);
        put(&p, LO_IDLE, mask ? HI(0, 0, 0, 0, 0, 0, A_MAD, 1, 0, ZERO, 0) : HI(C_B, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0));
        run_program(&p, mask ? CODE_PRELOAD(1, 0, 0) : 0, 0);
    } else {
        if (done || (rule == PGX_VG_FILL_NON_ZERO && coverages())) {
            if (!done) {
                bind_coverages();
                put(&p, LO_READ_R(2, 0, 2), 0);
            }

            const uint32_t coverage = HI(C_B, 0, 2, 1, 0, 0, 0, 0, 0, 0, 0); /* r0 = alpha of the table */
            if (mask)
                put(&p, LO_READ_R(1, 1, 3), coverage);
            put(&p, LO_IDLE, mask ? HI(C_MAD, 0, 3, 1, ZERO, 0, 0, 0, 0, 0, 0) : done ? HI_R0 : coverage);
            run_program(&p, CODE_PRELOAD(3, 1, 0), 0);
        } else {
            coverage_words(&p, rule, mask != 0, false, false);
            put(&p, LO_IDLE, mask ? HI(C_MAD, 0, 3, 1, ZERO, 0, 0, 0, 0, 0, 0) : HI_R0);
            run_program(&p, CODE_PRELOAD(3, 1, 0), 0);
        }
    }

    draw_box();
    pgx_i_tex_regs(0, &pgx_i.tex[0]);
}

static uint32_t enter(void) {
    if (!pgx_v.ready)
        return pgx_v_error(PGX_VG_ERR_NO_INIT);
    if (!pgx_i.cl)
        return pgx_v_error(PGX_VG_ERR_NO_BOUND_CL);

    g.left = pgx_i.left;
    pgx_i_nothing_left();
    pgx_i_restore(PGX_LOST_CLIP | PGX_LOST_TEX(0));
    g.lost = pgx_i.lost;
    pgx_i.lost = 0;

    return 0;
}

/* nothing drawn */
static void leave(void) {
    pgx_i.lost = (g.lost | LOST) & ~g.left;
    pgx_i.left = g.left;
}

/* The original library leaves its program, constants, textures and colour behind. */
static void leave_drawn(const pgx_v_paint* q, bool direct) {
    const bool colour = q->type == PGX_VG_PAINT_COLOR || q->plain;
    if (pgx_i.keep_state || (direct && colour)) {
        g.left = 0;
        leave();
        if (!pgx_i.keep_state) { /* this one is a mode like any other */
            pgx_i.left_blend = PGX_LEFT_BLEND | pgx_v.blend;
            pgx_i.color = pgx_i.shadow[PGX_REG_DRAW_COLOR / 4];
        }

        return;
    }

    if (colour)
        pgx_i.color = pgx_i.shadow[PGX_REG_DRAW_COLOR / 4];
    else if (!direct)
        pgx_i.color = 0xffffffffu;

    pgx_i.lost = g.lost & ~LOST;
    pgx_i.left = LOST;
}

/* Is the quad around a turned shape much smaller than the box around it? x, y: its middle, w, h: half its size */
static PGX_RARE void turned(const float* m, float x, float y, float w, float h) {
    const float ux = m[0] * w, uy = m[3] * w, vx = m[1] * h, vy = m[4] * h, area = fabsf(ux * vy - uy * vx);
    if (!((fabsf(ux) + fabsf(vx)) * (fabsf(uy) + fabsf(vy)) - area > 100) || area < 1)
        return;

    const float cx = m[0] * x + m[1] * y + m[2], cy = m[3] * x + m[4] * y + m[5], ku = pgx_i_len(vx, vy) / area,
                kv = pgx_i_len(ux, uy) / area;
    const float q[8] = {cx - ux - vx, cy - uy - vy, cx + ux - vx, cy + uy - vy,
                        cx + ux + vx, cy + uy + vy, cx - ux + vx, cy - uy + vy};
    pgx_i_copy(g.quad, q, sizeof q);
    g.side[0] = ux * ku;
    g.side[1] = uy * ku;
    g.side[2] = vx * kv;
    g.side[3] = vy * kv;
    g.turned = true;
}

static void fan_between(const float* box) {
    for (int i = 0; i < 2; i++) {
        const int sum = pgx_i_floor(box[i]) + pgx_i_ceil(box[i + 2]);
        if (pgx_i_dev.vg)
            g.centre[i] = g.fan[i] = (float)(sum / 2);
        else {
            g.centre[i] = 0.5f * (float)sum + 0.5f;
            g.fan[i] = (float)(int)g.centre[i];
        }
    }

    g.fan_x = pgx_i_fx(g.fan[0]);
    g.fan_y = pgx_i_fx(g.fan[1]);
}

/* The original library takes the middle of a slightly larger box and cuts it to a whole number. If the middle is a
   whole number, the last bit of the sum decides whether it stays that. */
static float fan_middle(int low, int high, float scale) {
    if ((low + high) & 1)
        return (float)((low + high) / 2);

    const float border = 0.5f + (scale > 0.001f && scale != 1 ? 1 / scale : 1), from = (float)low - border,
                to = (float)high + border;

    return (float)(int)((from + to) * 0.5f);
}

/* The mean of the corners of the box, also a little larger. Calculated like this because here as well the last bit can
   decide. */
static point corner_middle(const float* m, int x0, int y0, int x1, int y1) {
    if (m[1] == 0 && m[3] == 0)
        return apply(m, 0.5f * (float)(x0 + x1), 0.5f * (float)(y0 + y1));

    const float dx = 1.5f * pixel_along(row_x(m)), dy = 1.5f * pixel_along(row_y(m));
    const float l = (float)x0 - dx, t = (float)y0 - dy, r = (float)x1 + dx, b = (float)y1 + dy;
    const point p = apply(m, l, t), q = apply(m, r, t), u = apply(m, r, b), v = apply(m, l, b);

    return (point){(p.x + q.x + u.x + v.x) * 0.25f, (p.y + q.y + u.y + v.y) * 0.25f};
}

/* The centre of the fan: the middle of the box around the shape, whose sides are at whole numbers. With the vector unit
   all this is in the coordinates of the path. */
void pgx_v_aim(const float* box, const float* m) {
    const int x0 = pgx_i_floor(box[0]), y0 = pgx_i_floor(box[1]), x1 = pgx_i_ceil(box[2]), y1 = pgx_i_ceil(box[3]);
    g.quick = pgx_i_dev.vg && !g.cut && affine(m) && x0 > -REACH && y0 > -REACH && x1 < REACH && y1 < REACH;

    if (g.quick) {
        const bool same_size = m[0] == 1 && m[1] == 0 && m[3] == 0 && m[4] == 1;
        g.fan[0] = fan_middle(x0, x1, same_size ? 1 : row_x(m));
        g.fan[1] = fan_middle(y0, y1, same_size ? 1 : row_y(m));
    } else if (g.cut) {
        point low = {g.guard[2], g.guard[3]}, high = {g.guard[0], g.guard[1]};
        for (int i = 0; i < 4; i++) {
            const point p = clamped(apply(m, box[i & 1 ? 2 : 0], box[i & 2 ? 3 : 1]));
            low.x = pgx_i_minf(low.x, p.x);
            low.y = pgx_i_minf(low.y, p.y);
            high.x = pgx_i_maxf(high.x, p.x);
            high.y = pgx_i_maxf(high.y, p.y);
        }

        fan_between((const float[4]){low.x, low.y, high.x, high.y});
    } else {
        const point c = corner_middle(m, x0, y0, x1, y1);
        g.centre[0] = c.x + 0.5f;
        g.centre[1] = c.y + 0.5f;
        g.fan[0] = (float)(int)g.centre[0];
        g.fan[1] = (float)(int)g.centre[1];
    }

    g.fan_x = pgx_i_fx(g.fan[0]);
    g.fan_y = pgx_i_fx(g.fan[1]);
}

/* Pixels that a box in the coordinates of m can touch, inside clip rectangle, target and stencil */
static bool visible(const float* box, const float* m, float grow) {
    float b[4] = {box[0] - grow, box[1] - grow, box[2] + grow, box[3] + grow};
    if (!(b[0] <= b[2]) || !(b[1] <= b[3]))
        return false;

    float r[4]; /* after the matrix */
    g.turned = g.framed = g.flattened = false;
    if (affine(m)) {
        const float w = 0.5f * (b[2] - b[0]), h = 0.5f * (b[3] - b[1]), x = b[0] + w, y = b[1] + h;
        if (m[1] != 0 || m[3] != 0) {
            g.flattened = pgx_v_box_misses(m);
            if (!g.lines)
                turned(m, x, y, w, h);
        } else {
            g.flattened = fabsf(m[0]) <= 0.001f || fabsf(m[4]) <= 0.001f;
        }

        const float cx = m[0] * x + m[1] * y + m[2], cy = m[3] * x + m[4] * y + m[5],
                    ex = fabsf(m[0]) * w + fabsf(m[1]) * h, ey = fabsf(m[3]) * w + fabsf(m[4]) * h;
        r[0] = cx - ex;
        r[1] = cy - ey;
        r[2] = cx + ex;
        r[3] = cy + ey;
    } else {
        extent e = {{1e30f, 1e30f, -1e30f, -1e30f}, 0, 0, 0};
        for (int i = 0; i < 4; i++) {
            const point p = apply(m, b[i & 1 ? 2 : 0], b[i & 2 ? 3 : 1]);
            extend(&e, p.x, p.y);
        }

        copy_box(r, e.box);
    }

    if (!(r[0] >= -1e9f && r[1] >= -1e9f && r[2] <= 1e9f && r[3] <= 1e9f)) {
        if (m[0] != 0 || m[1] != 0 || m[3] != 0 || m[4] != 0) /* otherwise all of it is one point */
            pgx_v_error(PGX_VG_ERR_COORDS_OUT_OF_RANGE);

        return false;
    }

    static const int everything[4] = {0, 0, 32767, 32767};
    const int* clip = g.unclipped ? everything : pgx_i.clip;
    int w = pgx_i_min(pgx_i_min(clip[2], pgx_i.tex[0].w), pgx_v.w),
        h = pgx_i_min(pgx_i_min(clip[3], pgx_i.tex[0].h), pgx_v.h);
    g.clip[0] = clip[0];
    g.clip[1] = clip[1];
    g.clip[2] = w;
    g.clip[3] = h;
    g.box[0] = pgx_i_max(clip[0], pgx_i_floor(r[0]) - 1);
    g.box[1] = pgx_i_max(clip[1], pgx_i_floor(r[1]) - 1);
    g.box[2] = pgx_i_min(w, pgx_i_ceil(r[2]) + 1);
    g.box[3] = pgx_i_min(h, pgx_i_ceil(r[3]) + 1);
    if (g.box[0] >= g.box[2] || g.box[1] >= g.box[3])
        return false;

    if (w != pgx_i.clip[2] || h != pgx_i.clip[3] || g.unclipped) {
        pgx_i_clip(g.clip[0], g.clip[1], w, h);
        g.lost |= PGX_LOST_CLIP;
    }

    /* The limits of the original library, unless the target is too large for them */
    const bool same = g.box[2] < 1526 && g.box[3] < 1526;
    const float least = same ? -506.5f : -GUARD, most = same ? 1530.5f : GUARD;
    g.cut = !cutter.matrix && (r[0] < least || r[1] < least || r[2] > most || r[3] > most);
    if (g.lines && !g.cut) /* the GPU does the rest */
        g.inside = g.near = true;
    else {
        g.inside =
            r[0] >= (float)g.box[0] && r[1] >= (float)g.box[1] && r[2] <= (float)g.box[2] && r[3] <= (float)g.box[3];
        g.near = g.inside
                 || (!g.cut
                     && (r[2] - r[0]) * (r[3] - r[1])
                            < 2.0f * (float)(g.box[2] - g.box[0]) * (float)(g.box[3] - g.box[1]) + 1000);
        if (g.cut)
            g.turned = false;
        if (g.cut || !g.inside) {
            for (int i = 0; i < 4; i++) {
                if (g.cut && same)
                    g.guard[i] = i < 2 ? least : most;
                else
                    g.guard[i] = (float)g.box[i] + (i < 2 ? -4.0f : 4.0f);
            }
        }
    }

    if (g.cut || !g.fanless)
        pgx_v_aim(box, m);
    else
        g.quick = pgx_i_dev.vg && affine(m) && box[0] > -REACH && box[1] > -REACH && box[2] < REACH && box[3] < REACH;
    g.aa = pgx_v.quality & PGX_VG_QUALITY_NON_AA ? 0 : PGX_AA_ALL;
    int f = pgx_v.quality & 3;
    g.tol = f == PGX_VG_QUALITY_FASTER ? 0.25f : f == PGX_VG_QUALITY_MAXIMUM ? 0.05f : 0.1f;

    return true;
}

static bool ready_paint(const pgx_v_paint* q) {
    if (!q) {
        pgx_v_error(PGX_VG_ERR_BAD_HANDLE);
        return false;
    }

    if (q->plain) {
        pgx_v_error(PGX_VG_ERR_NO_RADIAL_ENABLED);
        g.reported = (pgx_v_paint*)q;
        return true;
    }

    if (q->type == PGX_VG_PAINT_COLOR || q->type == PGX_VG_PAINT_TEXTURE)
        return true;
    if (!q->grad) {
        pgx_v_error(PGX_VG_ERR_BAD_HANDLE);
        return false;
    }

    const bool lookups = q->type == PGX_VG_PAINT_GRAD_RADIAL && !pgx_i_dev.radial;

    return table(q->grad, lookups) && (!lookups || distances());
}

static const pgx_word stencil_colour = {0x000c0182u, 0x90280011u}; /* TEX3[pixel] = DRAW_COLOR */

static PGX_RARE void frame_like_original(const float* box, const float* m) {
    const float rest = pgx_i_dev.vg ? 0.5f : 0, part = 1.5f - rest;
    const float dx = rest + part * pixel_along(row_x(m)), dy = rest + part * pixel_along(row_y(m));
    const float x0 = (float)pgx_i_floor(box[0]) - dx, y0 = (float)pgx_i_floor(box[1]) - dy,
                x1 = (float)pgx_i_ceil(box[2]) + dx, y1 = (float)pgx_i_ceil(box[3]) + dy;
    const point a = apply(m, x0, y0), b = apply(m, x1, y0), c = apply(m, x1, y1), d = apply(m, x0, y1);
    const float v[8] = {a.x, a.y, b.x, b.y, c.x, c.y, d.x, d.y};

    pgx_i_copy(g.quad, v, sizeof v);
    g.turned = false;
    g.framed = true;

    /* The stencil will be cleared nowhere else. */
    pgx_i_copy(g.clip, g.box, sizeof g.clip);
    pgx_i_clip(g.clip[0], g.clip[1], g.clip[2], g.clip[3]);
    g.lost |= PGX_LOST_CLIP;
}

bool pgx_v_begin(const float* box, const float* m, float grow, const pgx_v_paint* q, uint8_t rule) {
    if (enter())
        return false;
    if (!visible(box, m, grow) || !ready_paint(q)) {
        leave();
        return false;
    }

    if (pgx_v.masking && !pgx_v.mask) {
        pgx_v_error(PGX_VG_ERR_INVALID_MASKING_OBJ);
        leave();
        return false;
    }

    if (q->type == PGX_VG_PAINT_GRAD_CONICAL && q->exact)
        g.turned = false; /* its triangles cover the box */
    /* The programs for the stencil in one piece. The first one writes the colour through a texture unit of its own, so
       that unit 3 does not have to change; the others follow in start_adding(). */
    /* r1 + r3, r1 - r3 */
    static const pgx_word with_unit[3] = {
        {LO_OUT | 2 << 7, HI_END | 0x10280011u}, {0x080c0182u, 0x8a9f5a24u}, {0x080c0182u, 0x8a9f5a34u}};
    /* colour in texture 3; r1 + C3, r1 - C3 */
    static const pgx_word without[4] = {{LO_OUT | 1 << 7, HI_END | 0x10280011u},
                                        {0x000c0182u, 0x90280011u},
                                        {0x000c0182u, 0x9004c218u},
                                        {0x000c0182u, 0x900cc218u}};
    const uint32_t base = (uint32_t)pgx_v.stencil.base_phys;
    bind_stencil(PGX_L8);
    pgx_i_set(PGX_REG_MATMULT, PGX_MATMULT_TRANSLATE); /* nothing here has a texture: 24 cycles less per primitive */
    g.words = pgx_i_dev.vg ? pgx_i_program(with_unit, 3) : pgx_i_program(without, 4);
    g.stroking = rule == PGX_VG_STROKE;
    if (g.stroking && affine(m) && !g.cut) { /* strokes end where the original library ends them */
        const float x0 = box[0] - grow, y0 = box[1] - grow, x1 = box[2] + grow, y1 = box[3] + grow;
        const point a = apply(m, x0, y0), b = apply(m, x1, y0), c = apply(m, x1, y1), d = apply(m, x0, y1);
        const float v[8] = {a.x, a.y, b.x, b.y, c.x, c.y, d.x, d.y};
        pgx_i_copy(g.quad, v, sizeof v);
        g.turned = false;
        g.framed = true;
    } else if (g.flattened && !g.stroking && !g.cut && !cutter.matrix) {
        frame_like_original(box, m);
    }

    g.inverting = !pgx_i_dev.vg && rule == PGX_VG_FILL_EVEN_ODD;
    if (base & 3) {
        pgx_i_code(CODE(pgx_i_program(&stencil_colour, 1)));
        pgx_i_set(PGX_REG_ROP, 1);
        pgx_i_set(PGX_REG_DRAW_COLOR, g.inverting || g.stroking ? 0 : 0x80808080u);
        draw_box();
        return true;
    }

    /* four bytes at once, as the GPU fills one pixel per cycle whatever its size */
    const bool clip = g.turned || g.clip[0] > 0;
    const uint32_t unit = pgx_i_dev.vg ? 2 : 1;
    if (clip)
        pgx_i_clip(0, 0, pgx_v.w / 4, pgx_v.h);
    uint32_t* w = pgx_i_room(20);
    if (!w) {
        leave();
        return false;
    }

    if (unit == 2) {
        pgx_i_keep(&w, PGX_REG_TEX_BASE(2), base);
        pgx_i_keep(&w, PGX_REG_TEX_BASE(2) + 4, (uint32_t)PGX_RGBA8888 << 24 | (uint32_t)pgx_v.w);
        pgx_i_keep(&w, PGX_REG_TEX_BASE(2) + 8, pgx_i_yx(pgx_v.w / 4, pgx_v.h));
    } else {
        pgx_i_keep(&w, PGX_REG_TEX_BASE(1), base);
        pgx_i_keep(&w, PGX_REG_TEX_BASE(1) + 4, (uint32_t)PGX_RGBA8888 << 24 | (uint32_t)pgx_v.w);
        pgx_i_keep(&w, PGX_REG_TEX_BASE(1) + 8, pgx_i_yx(pgx_v.w / 4, pgx_v.h));
    }

    pgx_i_keep(&w, PGX_REG_ROP, 1);
    pgx_i_keep(&w, PGX_REG_DRAW_COLOR, g.inverting || g.stroking ? 0 : 0x80808080u);
    pgx_i_keep(&w, PGX_REG_CODEPTR, CODE(g.words));
    if (unit == 2)
        pgx_i_keep(&w, PGX_REG_CODEPTR2, CODE(g.words));
    pgx_i_end(w);
    /* the centres of the four are up to 1.5 pixels away from each of them */
    if (g.turned)
        fill_quad_around(3.2f, 0.25f);
    else
        fill_box(g.box[0] / 4, g.box[1], (g.box[2] + 3) / 4, g.box[3], 0);
    if (clip)
        pgx_i_clip(g.clip[0], g.clip[1], g.clip[2], g.clip[3]);

    return true;
}

/* The matrix of the vertices is always off except while a shape is drawn, as pgx_init() leaves it. It stays on only
   after a list was full, until something is drawn with the next one. */
static void matrix_off(void) {
    if (!g.matrix_on)
        return;

    uint32_t* w = pgx_i_room(2);
    if (!w) {
        pgx_i.lost |= PGX_LOST_VERTEX_MODE;
        return;
    }

    pgx_i_put(&w, PGX_REG_VERTEX_MODE, 1);
    pgx_i_end(w);
    g.matrix_on = false;
}

/* programs that add to the stencil: r1 = stencil, r3 = coverage */
static void start_adding(void) {
    matrix_off();
    if (g.stroking) {
        pgx_i_set(PGX_REG_DRAW_COLOR, 0xffffffffu);
        pgx_i_set(PGX_REG_ROP, 1);
        pgx_i_code(CODE(pgx_i_program(&stencil_colour, 1)));
    } else if (g.inverting) {
        g.step[0] = g.step[1] = CODE(g.words + 1);
        pgx_i_set(PGX_REG_DRAW_COLOR, 0xffffffffu);
        pgx_i_set(PGX_REG_ROP, PGX_BF_INVDESTCOLOR); /* and smoothed edges mix the old value with the inverted one */
        pgx_i_set(PGX_REG_CODEPTR, g.step[0]);
    } else if (pgx_i_dev.vg) {
        uint32_t c = CODE_PRELOAD(3, 1, 1);
        g.step[0] = c | CODE(g.words + 1);
        g.step[1] = c | CODE(g.words + 2);
        uint32_t* w = pgx_i_room(10);
        if (!w)
            return;

        pgx_i_put(&w, PGX_REG_FAN_X, g.fan_x);
        pgx_i_put(&w, PGX_REG_FAN_Y, g.fan_y);
        pgx_i_keep(&w, PGX_REG_CODEPTR, g.step[0]);
        pgx_i_keep(&w, PGX_REG_CODEPTR2, g.step[1]);
        pgx_i_keep(&w, PGX_REG_ROP, 0x00010001u);
        pgx_i_end(w);
    } else {
        g.step[0] = CODE_PRELOAD(3, 1, 1) | CODE(g.words + 2);
        g.step[1] = CODE_PRELOAD(3, 1, 1) | CODE(g.words + 3);
        pgx_i_set(PGX_REG_CONST(3), 0x10101010u);
        pgx_i_set(PGX_REG_ROP, 1);
        pgx_i_set(PGX_REG_CODEPTR, g.step[0]);
    }
}

static void vertex_matrix(const float* m) {
    if (same9(m, identity))
        return; /* as it is after vg_init() */

    uint32_t* w = pgx_i_room(14);
    if (!w)
        return;

    for (uint32_t i = 0; i < 6; i++, w += 2) {
        w[0] = PGX_REG_VERTEX_MATRIX(i);
        w[1] = pgx_i_bits(m[i]);
    }

    w[0] = PGX_REG_VERTEX_MODE;
    w[1] = 0;
    pgx_i_end(w + 2);
    g.matrix_on = true;
}

void pgx_v_add_fill(const pgx_v_shape* s, const float* m) {
    static const sink k = {fill_move, fill_line,  fill_quad,    fill_cubic, fill_close,
                           fill_line, fill_close, fill_nowhere, 0,          0};
    take_matrix(m);

    if (g.cut) { /* the fan is in the middle of what is left */
        extent e = {{1e30f, 1e30f, -1e30f, -1e30f}, 0, 0, 0};
        g.measured = &e;
        g.open = false;
        walk(s, &k);
        fill_close();
        g.measured = 0;
        if (e.box[0] <= e.box[2])
            fan_between(e.box);
    }

    start_adding();
    if (g.quick)
        vertex_matrix(m);
    g.open = false;
    g.linked = g.inverting;
    if (!g.inverting && !g.quick) {
        const float size[2] = {(float)pgx_i.tex[0].w, (float)pgx_i.tex[0].h};
        for (int i = 0; i < 2; i++) {
            const float kept_inside = pgx_i_maxf(0, pgx_i_minf(size[i], g.fan[i]));
            if (kept_inside != g.fan[i])
                g.centre[i] = g.fan[i] = kept_inside;
        }
    }

    g.fan_moved = false;

    if (!walk(s, &k))
        pgx_v_error(PGX_VG_ERR_INVALID_VERTEX_DATA);
    fill_close();
    matrix_off();
}

/* Keys in the blend mode. False: nothing is left to paint. */
static PGX_RARE bool keys_behind_stencil(painting* p, uint8_t rule, int how) {
    const uint32_t mode = pgx_v.blend;
    if (mode & PGX_BLOP_SRC_CKEY) {
        if (!p->texel)
            return ((p->fill ^ pgx_i.constant[2]) & 0xffffffu) != 0;

        if (how != 1) { /* C2 is in use otherwise */
            convert(rule, 0);
            bind_stencil(PGX_A8);
        }

        pgx_i_set(PGX_REG_CONST(2), pgx_i.constant[2]);
        p->keyed = true;
    }

    /* The register gets them only if the ROP does the blending. */
    if ((mode & 0xf0fu) == PGX_BL_SRC_OVER)
        p->rop |= mode & TARGET_KEYS;

    return true;
}

void pgx_v_end(uint8_t rule, const pgx_v_paint* q, const float* m, float alpha) {
    painting p;
    int how = pgx_i_dev.vg ? 1 : 2;
    uint32_t format = PGX_L8;
    if (g.inverting || g.stroking) {
        how = 1;
        format = PGX_A8;
    }

    if (pgx_i_dev.vg && !g.stroking)
        format = rule == PGX_VG_FILL_EVEN_ODD ? PGX_COV_EVENODD : PGX_COV_NONZERO;
    bind_stencil(format);
    if (pgx_v.masking) {
        constants(0);
        convert(rule, pgx_v.mask);
        how = 1;
        bind_stencil(PGX_A8);
    }

    if (paint(q, m, alpha, &p)) {
        constants(p.lerp ? pgx_i.constant[1] : p.color);
        if (!p.texel)
            pgx_i_set(PGX_REG_DRAW_COLOR, p.fill);
        if (pgx_v.blend & (OPERATIONS | TARGET_KEYS)) {
            if (!keys_behind_stencil(&p, rule, how)) {
                leave();
                return;
            }

            if (p.keyed)
                how = 1;
        }

        if (how == 2 && coverages()) {
            if (!p.lookup) {
                bind_coverages();
                how = 3;
            } else if (rule == PGX_VG_FILL_NON_ZERO) { /* the paint needs texture 2 itself; two short programs are
                                                          faster than one that calculates */
                convert(rule, 0);
                bind_stencil(PGX_A8);
                paint(q, m, alpha, &p);
                constants(p.lerp ? pgx_i.constant[1] : p.color);
                how = 1;
            }
        }

        if (!paint_program(&p, rule, how)) { /* not possible in one program: in two passes */
            convert(rule, 0);
            bind_stencil(PGX_A8);
            paint(q, m, alpha, &p);
            paint_program(&p, rule, 1);
        }

        if (!p.sectors)
            draw_box();
        else if (q->exact)
            draw_sectors(q, m);
        else
            draw_quadrants(q, draw_box);
    }

    leave_drawn(q, false);
}

/* ------------------------------------------------------------------ strokes */
/* A stroke is a set of pieces, painted one over the other: a quad for each line or chord, joins and caps. Pieces,
   corners and their order are those of the original library, as every difference is visible where smooth edges overlap.
 */
typedef struct segment_s_ {
    point a, b;
    point d; /* direction */
    point n; /* half the width in that direction */
    point m; /* the same at the start, where it can be that of the segment before */
} segment_t;

static PGX_THREAD_LOCAL struct pen_s {
    float h;       /* half the width */
    bool thin;     /* lines of one pixel */
    float width;   /* as set; the limit of miters refers to it */
    bool drew;     /* there was more than a move */
    bool open;     /* caps are due: the last part was not closed, or there was none yet */
    bool cut;      /* some of its lines are at the border */
    point point;   /* there, if it "stays" */
    bool stays;    /* the last point was the one before again */
    float hx, hy;  /* half the width along x and y; only different for shapes */
    bool placed;   /* points are transformed before curves are divided */
    bool outline;  /* of a shape: its curves and lines meet without corners */
    bool seamless; /* that includes its start */
    bool loop;     /* a shape: with dashes it always has caps at its ends, and a corner where they meet */
} pen;

enum sides_e {
    LONG_SIDES = PGX_AA_E0 | PGX_AA_E2,
    START_SIDE = PGX_AA_E3,
    END_SIDE = PGX_AA_E1,
    OUTER_SIDES = PGX_AA_E1 | PGX_AA_E2,
    CAP_SIDES = PGX_AA_E1 | PGX_AA_E2 | PGX_AA_E3
};

PGX_INLINE point left_of(point p, point n) {
    return (point){p.x - n.y, p.y + n.x};
}

PGX_INLINE point right_of(point p, point n) {
    return (point){p.x + n.y, p.y - n.x};
}

/* The vector unit rounds the corners itself, for negative ones differently from pgx_i_poly(). */
static void float_piece(const point* v, int n, uint32_t cmd) {
    uint32_t* w = pgx_i_room(18);
    if (!w)
        return;

    for (int i = 0; i < n; i++)
        w = float_vertex(w, i, v[i]);
    w[0] = PGX_CMD_HOLD | PGX_REG_DRAW_CMD;
    w[1] = cmd;
    pgx_i_end(w + 2);
}

/* corners in the coordinates of the path */
static void piece(const point* v, int n, uint32_t smooth) {
    const uint32_t cmd = (n == 4 ? PGX_DRAW_QUAD : PGX_DRAW_TRIANGLE) | (g.aa & smooth);

    if (g.quick) {
        float_piece(v, n, cmd);
        return;
    }

    float q[24];
    for (int i = 0; i < n; i++) {
        const point p = pen.thin || pen.placed ? v[i] : moved(v[i]);
        q[2 * i] = p.x;
        q[2 * i + 1] = p.y;
    }

    place(q, n, g.aa & smooth);
}

enum sight_e {
    SEEN,
    FAR,
    HIDDEN
};

static int where(const float* q, int n) {
    if (g.near)
        return SEEN;

    float x0 = q[0], y0 = q[1], x1 = q[0], y1 = q[1];
    for (int i = 1; i < n; i++) {
        const float x = q[2 * i], y = q[2 * i + 1];
        x0 = pgx_i_minf(x0, x);
        x1 = pgx_i_maxf(x1, x);
        y0 = pgx_i_minf(y0, y);
        y1 = pgx_i_maxf(y1, y);
    }

    if (x1 < (float)g.box[0] || y1 < (float)g.box[1] || x0 > (float)g.box[2] || y0 > (float)g.box[3])
        return HIDDEN;

    return g.cut && (x0 < -GUARD || y0 < -GUARD || x1 > GUARD || y1 > GUARD) ? FAR : SEEN;
}

/* after the matrix; q has room for 12 corners */
static void place(float* q, int n, uint32_t smooth) {
    static const uint32_t edges[4] = {PGX_AA_E0, PGX_AA_E1, PGX_AA_E2, PGX_AA_E3};
    bool f[12]; /* edge from corner i to the next one is smooth */
    const int w = where(q, n);
    if (w == HIDDEN)
        return;

    if (w == SEEN) {
        const uint32_t cmd = (n == 4 ? PGX_DRAW_QUAD : PGX_DRAW_TRIANGLE) | smooth;
        if (pgx_i_dev.vg)
            float_piece((const point*)q, n, cmd);
        else
            pgx_i_poly(q, n, cmd);

        return;
    }

    for (int i = 0; i < n; i++)
        f[i] = (smooth & edges[i]) != 0;
    for (int s = 0; s < 4; s++) { /* cut at the four sides of the guard rectangle, outside of the box */
        const float c = g.guard[s], sign = s < 2 ? 1.0f : -1.0f;
        const int axis = s & 1;
        bool h[12];
        float r[24];
        int k = 0;
        for (int i = 0; i < n; i++) {
            const float *a = &q[2 * i], *b = &q[2 * ((i + 1) % n)];
            const float da = (a[axis] - c) * sign, db = (b[axis] - c) * sign;
            if (da >= 0) {
                r[2 * k] = a[0];
                r[2 * k + 1] = a[1];
                h[k++] = f[i];
            }

            if ((da >= 0) != (db >= 0)) {
                const float t = da / (da - db);
                r[2 * k] = a[0] + t * (b[0] - a[0]);
                r[2 * k + 1] = a[1] + t * (b[1] - a[1]);
                h[k++] = da < 0 && f[i];
            }
        }

        n = k;
        if (n < 3)
            return;

        for (int i = 0; i < n; i++) {
            q[2 * i] = r[2 * i];
            q[2 * i + 1] = r[2 * i + 1];
            f[i] = h[i];
        }
    }

    for (int i = 1; i + 1 < n; i++) {
        const uint32_t aa = (f[i] ? PGX_AA_E1 : 0) | (i == 1 && f[0] ? PGX_AA_E0 : 0)
                            | (i + 2 == n && f[n - 1] ? PGX_AA_E2 | PGX_AA_E3 : 0);
        POLY(3, PGX_DRAW_TRIANGLE | aa, q[0], q[1], q[2 * i], q[2 * i + 1], q[2 * i + 2], q[2 * i + 3]);
    }
}

static segment_t segment(point a, point b) {
    const float dx = b.x - a.x, dy = b.y - a.y, k = 1 / pgx_i_sqrt(dx * dx + dy * dy);
    const point d = {dx * k, dy * k}, n = {pen.hy * d.x, pen.hx * d.y};

    return (segment_t){a, b, d, n, n};
}

static void body(const segment_t* s, uint32_t ends) {
    const point v[4] = {left_of(s->a, s->m), left_of(s->b, s->n), right_of(s->b, s->n), right_of(s->a, s->m)};
    piece(v, 4, LONG_SIDES | ends);
}

PGX_INLINE bool straight(const segment_t* a, const segment_t* b) {
    return fabsf(a->d.x * b->d.y - a->d.y * b->d.x) < 0.05f;
}

/* Exactly this formula: its rounding decides at flat corners. */
static int area(point a, point b, point c) {
    return (int)(0.5f * fabsf((c.y - a.y) * b.x + (b.y - c.y) * a.x + (a.y - b.y) * c.x));
}

/* Does the line cover this point? With areas in whole pixels, like the original library. */
static bool covers(const segment_t* s, point p) {
    const point a = left_of(s->a, s->m), b = left_of(s->b, s->n), c = right_of(s->b, s->n), d = right_of(s->a, s->m);

    return area(p, a, b) + area(p, b, c) + area(p, c, d) + area(p, d, a) <= area(a, b, c) + area(a, c, d);
}

/* Where the lines through p, q and r, s meet. False: they are parallel, with the threshold of the original library. */
static bool crossing(point p, point q, point r, point s, point* x) {
    const float a = q.y - p.y, b = p.x - q.x, c = a * p.x + b * p.y;
    const float d = s.y - r.y, e = r.x - s.x, f = d * r.x + e * r.y, det = a * e - d * b;
    if (fabsf(det) < 1e-5f)
        return false;

    *x = (point){(e * c - b * f) / det, (a * f - d * c) / det};

    return true;
}

/* The point where two lines meet, up to rounding: the original library calculates it from the ends of both. False: they
   are parallel. */
static bool joint(const segment_t* a, const segment_t* b, bool right, point* p) {
    const point al = left_of(a->b, a->n), ar = right_of(a->b, a->n), bl = left_of(b->a, b->n),
                br = right_of(b->a, b->n);

    return right ? crossing(ar, al, br, bl, p) : crossing(al, ar, bl, br, p);
}

PGX_INLINE point in_target(point p) {
    return pen.placed ? p : moved(p);
}

/* A circle around the point where two lines meet. Without the vector unit it is calculated from the corners in the
   target. */
static void round_join(const segment_t* a, const segment_t* b) {
    point p;
    if (g.quick) {
        if (!joint(a, b, false, &p))
            return;

        const float* m = g.m;
        const bool large = pgx_i_maxf(m[0] * m[0] + m[1] * m[1], m[3] * m[3] + m[4] * m[4]) > 4;
        const float radius = pen.placed ? 0.5f * pen.width : pen.h;
        pgx_i_disc(p.x, p.y, radius, g.aa != 0, large);
        return;
    }

    const point l = in_target(left_of(b->a, b->n)), r = in_target(right_of(b->a, b->n));
    if (!crossing(in_target(left_of(a->b, a->n)), in_target(right_of(a->b, a->n)), l, r, &p))
        return;

    pgx_i_disc(p.x, p.y, 0.5f * near_length(l.x - r.x, l.y - r.y), g.aa != 0, false);
}

/* On which side do the lines leave a gap? Not on that side whose corners the other line covers. As areas are cut to
   whole pixels, the original library misses this for some thin lines and draws the miter on the wrong side. */
static bool gap_on_right(const segment_t* a, const segment_t* b) {
    if (covers(b, left_of(a->b, a->n)) || covers(a, left_of(b->a, b->n)))
        return true;
    if (covers(b, right_of(a->b, a->n)) || covers(a, right_of(b->a, b->n)))
        return false;

    /* The lines do not touch, for example because one begins with a gap. */
    const float y = left_of(a->b, a->n).y;

    return (y <= right_of(a->b, a->n).y) != (y <= left_of(b->a, b->n).y);
}

/* Corners of a miter: the outer sides of both lines meet in its tip. The limit applies to its length from there to
   where the inner sides meet. False: it is longer. */
static bool miter(const segment_t* a, const segment_t* b, point* v) {
    const point al = left_of(a->b, a->n), ar = right_of(a->b, a->n), bl = left_of(b->a, b->m),
                br = right_of(b->a, b->m);
    point l, r;
    if (b->a.x == b->b.x && b->a.y == b->b.y)
        return false; /* a dash without length has no direction */
    if (!crossing(left_of(a->a, a->m), al, bl, left_of(b->b, b->n), &l))
        return false;
    if (!crossing(right_of(a->a, a->m), ar, br, right_of(b->b, b->n), &r))
        return false;
    if (near_length(l.x - r.x, l.y - r.y) > pgx_v.miter * pen.width)
        return false;

    const bool right = gap_on_right(a, b);
    if (!joint(a, b, right, &v[0]))
        return false;

    v[1] = right ? ar : al;
    v[2] = right ? r : l;
    v[3] = right ? br : bl;

    return true;
}

static void join(const segment_t* a, const segment_t* b, bool smooth) {
    if (!smooth && pgx_v.join == PGX_VG_JOIN_ROUND) {
        round_join(a, b);
        return;
    }

    point v[4];
    if (!smooth && pgx_v.join == PGX_VG_JOIN_MITER && miter(a, b, v)) {
        piece(v, 4, OUTER_SIDES);
        return;
    }

    v[0] = left_of(a->b, a->n);
    v[1] = left_of(b->a, b->m);
    v[2] = right_of(a->b, a->n);
    v[3] = right_of(b->a, b->m);
    piece(v, 4, LONG_SIDES);
}

/* Half a circle on the side from l to r, turned from r. The original library stops one step too early, which is hard to
   see. */
static void round_cap(point l, point r, bool forward) {
    /* Cosine and sine of half a circle divided by 16, 24, ... 48, as the original library calculates them. It takes the
       number from the width as it was set, whatever the matrix does to it. */
    static const float turn[5][2] = {{0.980785191f, 0.195117891f},
                                     {0.991444826f, 0.130556107f},
                                     {0.995184720f, 0.0980451703f},
                                     {0.996917307f, 0.0784842968f},
                                     {0.997858942f, 0.0654256940f}};
    const int fineness = pgx_i_min((int)(pgx_i_minf(pen.h, 1000) * 0.942477882f + 0.5f), 96),
              step = pgx_i_max(0, (fineness - 17) / 16);
    const float h = pen.h, co = turn[step][0], si = forward ? turn[step][1] : -turn[step][1];
    const int corners = 14 + 8 * step; /* between the ends */
    if (!g.quick) {
        l = in_target(l);
        r = in_target(r);
    }

    const point c = {(l.x + r.x) * 0.5f, (l.y + r.y) * 0.5f};
    float x = (r.x - l.x) / (2 * h), y = (r.y - l.y) / (2 * h); /* a turning direction, in this order of calculation */
    point last = {h * x + c.x, h * y + c.y};
    uint32_t* w = pgx_i_room(4 * 2 + 7 * 6);
    if (!w)
        return;

    w = pgx_i_corner(w, 0, c.x - h * x, c.y - h * y);
    w = pgx_i_corner(w, 1, last.x, last.y);
    for (int i = 0, left = 7; i < corners; i++, left--) {
        if (!left) {
            pgx_i_end(w);
            w = pgx_i_room(4 + 7 * 6);
            if (!w)
                return;

            left = 7;
        }

        const float u = x * co - y * si;
        y = x * si + y * co;
        x = u;
        const bool end = i == corners - 1;
        if (end)
            w = pgx_i_corner(w, 1, last.x, last.y);
        last = (point){h * x + c.x, h * y + c.y};
        w = pgx_i_corner(w, i & 1 && !end ? 1 : 2, last.x, last.y);
        w[0] = PGX_CMD_HOLD | PGX_REG_DRAW_CMD;
        w[1] = PGX_DRAW_TRIANGLE | (g.aa & (end ? CAP_SIDES : PGX_AA_E1));
        w += 2;
    }

    pgx_i_end(w);
}

static void cap_with(point p, const segment_t* s, bool end, int kind, uint32_t sides) {
    if (kind == PGX_VG_CAP_BUTT)
        return;

    const point l = left_of(p, s->n), r = right_of(p, s->n);
    if (kind == PGX_VG_CAP_ROUND) {
        round_cap(l, r, end);
        return;
    }

    const float ux = r.x - l.x, uy = r.y - l.y, k = near_length(ux, uy);
    const point e = {pen.h * (ux / k), pen.h * (uy / k)};
    const point v[4] = {l, r, end ? left_of(r, e) : right_of(r, e), end ? left_of(l, e) : right_of(l, e)};
    piece(v, 4, sides);
}

static void cap(point p, const segment_t* s, bool end, int kind) {
    cap_with(p, s, end, kind, CAP_SIDES);
}

/* After a line without length the end has the direction that a point has, as in the original library. */
static void cap_of_point(point p, float h) {
    const segment_t s = {p, p, {1, 0}, {h, 0}, {h, 0}};
    if (pgx_v.cap1 != PGX_VG_CAP_SQUARE) {
        cap(p, &s, true, pgx_v.cap1);
        return;
    }

    const point v[4] = {{p.x, p.y - h}, {p.x + pen.h, p.y - h}, {p.x + pen.h, p.y + h}, {p.x, p.y + h}};
    piece(v, 4, LONG_SIDES | END_SIDE);
}

/* ---- the points of one part of the path: x, y, and whether a curve goes on there */
static bool reserve(int more) {
    if (pgx_v.npts + more <= pgx_v.maxpts)
        return true;

    const int n = pgx_i_max(2 * pgx_v.maxpts, pgx_v.npts + more + 127);
    float* q = pgx_host_malloc((size_t)n * 3 * sizeof *q);
    if (!q) {
        pgx_i_error(PGX_ERR_OUT_OF_HOST_MEMORY);
        return false;
    }

    if (pgx_v.pts) {
        pgx_i_copy(q, pgx_v.pts, (size_t)pgx_v.npts * 3 * sizeof *q);
        pgx_host_free(pgx_v.pts);
    }

    pgx_v.pts = q;
    pgx_v.maxpts = n;

    return true;
}

static bool store(point p, bool smooth) {
    if (!reserve(1))
        return false;

    float* q = &pgx_v.pts[3 * pgx_v.npts];
    if (pgx_v.npts) { /* less than 1/300 is no line for the original library */
        const float dx = p.x - q[-3], dy = p.y - q[-2];
        pen.stays = dx * dx + dy * dy <= 1e-5f;
        if (pen.stays) {
            q[-3] = p.x;
            q[-2] = p.y;
            pen.point = p;
            return true;
        }
    } else
        pen.stays = false;

    pgx_v.npts++;
    q[0] = p.x;
    q[1] = p.y;
    q[2] = smooth;

    return true;
}

PGX_INLINE point stored(int i) {
    return (point){pgx_v.pts[3 * i], pgx_v.pts[3 * i + 1]};
}

#define BORDER 2.0f

PGX_INLINE bool at_border(int i) { /* does the line to this point run along the border? */
    return pgx_v.pts[3 * i + 2] == BORDER;
}

PGX_INLINE bool inside_curve(int i) {
    return pgx_v.pts[3 * i + 2] == 1;
}

/* A curve is halved until the middle of a part is close to its chord, and then once more. The size of the stroke does
   not matter. */
static void divide_quad(point a, point b, point e, float limit, int depth) {
    const point ab = middle(a, b), be = middle(b, e), m = middle(ab, be);
    const float dx = e.x - a.x, dy = e.y - a.y, area = (m.x - a.x) * dy - (m.y - a.y) * dx;

    if (depth == DEEPEST || area * area <= limit * (dx * dx + dy * dy)) {
        store(m, true);
        store(e, true);
        return;
    }

    divide_quad(a, ab, m, limit, depth + 1);
    divide_quad(m, be, e, limit, depth + 1);
}

/* The same for a cubic curve; here the second derivative in the middle decides. */
static void divide_cubic(point a, point b, point c, point e, int depth) {
    const point ab = middle(a, b), bc = middle(b, c), ce = middle(c, e), l = middle(ab, bc), r = middle(bc, ce),
                m = middle(l, r);
    const float x = 0.75f * (a.x - b.x - c.x + e.x), y = 0.75f * (a.y - b.y - c.y + e.y);

    if (depth == DEEPEST || (depth && pgx_i_maxf(fabsf(x), fabsf(y)) <= 1)) {
        store(m, true);
        store(e, true);
        return;
    }

    divide_cubic(a, ab, l, m, depth + 1);
    divide_cubic(m, r, ce, e, depth + 1);
}

static void curve_ends(void) {
    if (arc_goes_on)
        return;

    pgx_v.pts[3 * pgx_v.npts - 1] = 0;
}

/* ---- lines without dashes */
/* The join of the last two pieces of a line or dash, if they are straight: not needed, but the original library draws
   it. */
static void straight_join(const segment_t* a, const segment_t* b, bool smooth) {
    if (pgx_v.join == PGX_VG_JOIN_MITER) {
        /* The original library calculates this miter from the second line alone. The result is a spike to infinity, of
           which in most cases nothing is inside the target. */
        segment_t own = *b;
        own.m = own.n;
        point v[4];
        if (miter(b, &own, v))
            piece(v, 4, OUTER_SIDES);
        else
            join(a, b, true);
    } else if (smooth || pgx_v.join == PGX_VG_JOIN_BEVEL) {
        join(a, b, smooth);
    }
}

/* What the original library still has of the lines before, also of those in earlier paths. Parts of a path without a
   line get the caps and corners of that. */
typedef enum kept_line_e {
    KEPT_NOTHING, /* caps have used it up */
    KEPT_LINE,
    KEPT_POINT /* a line without length: a and the width */
} kept_line_t;

static PGX_THREAD_LOCAL struct kept_s {
    segment_t first, line;           /* the first line and the one that was there last */
    segment_t first_dash, last_dash; /* lines without dashes leave these alone */
    uint8_t shape;                   /* of "line" */
    bool drawn;                      /* there was a line after the last caps */
} kept;

static PGX_RARE void kept_end(void);

static void keep_line(const segment_t* s) {
    kept.line = *s;
    kept.shape = KEPT_LINE;
}

static void keep_point(point p) {
    kept.line = (segment_t){p, p, {1, 0}, {pen.hx, 0}, {pen.hx, 0}};
    kept.shape = KEPT_POINT;
}

/* of a part that ends without caps */
static void keep_dashes(const segment_t* first, const segment_t* last) {
    if (!pen.thin) {
        kept.first_dash = *first;
        kept.last_dash = *last;
    } else
        kept.first_dash = kept.last_dash;

    kept.first = kept.last_dash;
    keep_line(&kept.last_dash);
}

static void keep_nothing(void) {
    kept.shape = KEPT_NOTHING;
    kept.drawn = false;
}

/* If there are just two lines, the original library draws the corner between them once more at the end. */
static void second_join(const segment_t* a, const segment_t* b, bool smooth, bool closed) {
    const bool on = straight(a, b);
    if (on && !(closed && pgx_v.join == PGX_VG_JOIN_MITER))
        straight_join(a, b, smooth);
    else if (on || smooth || pgx_v.join == PGX_VG_JOIN_BEVEL || pgx_v.join == PGX_VG_JOIN_ROUND)
        join(a, b, on || smooth);
}

static void whole_part(int n, bool closed) /* n points; closed: the last one is the first one */
{
    const int count = n - 1; /* segments */
    /* With more than one segment the original library smoothes the ends only if neither has a cap. */
    /* The original library leaves out the corner at the start of a closed part, except in the last part of a path. */
    const bool corner = closed && (!more_parts || pgx_v.exact_paths);
    const bool start = !corner && pgx_v.cap0 == PGX_VG_CAP_BUTT, end = !corner && pgx_v.cap1 == PGX_VG_CAP_BUTT;
    const uint32_t start_side = start && (end || count == 1) ? START_SIDE : 0,
                   end_side = end && (start || count == 1) ? END_SIDE : 0;
    const bool round = pgx_v.join == PGX_VG_JOIN_ROUND;
    const segment_t first = segment(stored(0), stored(1));
    segment_t before = first;

    /* The first segment is drawn last, and its join to the second one twice if there are not more. */
    for (int i = 1; i < count; i++) {
        segment_t s = segment(stored(i), stored(i + 1));
        const bool last = i == count - 1;
        if (!straight(&before, &s))
            join(&before, &s, pen.outline || inside_curve(i));
        else {
            /* A second line that goes back over the start of the first one gets its corners the other way round. */
            const bool back = i == 1 && covers(&s, first.a);
            s.m = back ? (point){-before.n.x, -before.n.y} : before.n;
        }

        if (corner && last && !(round && count == 2 && straight(&s, &first)))
            join(&s, &first, pen.seamless);
        body(&s, last ? end_side : 0);
        before = s;
    }

    body(&first, start_side | (count == 1 ? end_side : 0));
    if (count == 2)
        second_join(&first, &before, inside_curve(1), closed);

    kept.first = first;
    if (closed) {
        if (pen.stays)
            keep_point(pen.point);
        else
            keep_line(&before);
        kept.drawn = true;
        return;
    }

    keep_nothing();
    cap_with(first.a, &first, false, pgx_v.cap0, pen.stays ? LONG_SIDES | START_SIDE : CAP_SIDES);
    if (pen.stays)
        cap_of_point(before.b, pen.h);
    else
        cap(before.b, &before, true, pgx_v.cap1);
}

/* ---- thin lines */

/* Without vector unit a dash of one pixel is a quad whose ends lie across the diagonal of a pixel. */
static void thin_dash(const segment_t* s, uint32_t ends) {
    if (g.quick) {
        const point v[2] = {s->a, s->b};
        float_piece(v, 2, PGX_DRAW_THIN_LINE | g.aa);
        return;
    }

    const float dx = s->b.x - s->a.x, y = fabsf(dx) <= 0.5f ? -0.5f : 0.5f,
                x = y < 0 || s->d.x * s->d.y > 0 ? 0.5f : -0.5f;
    const point v[4] = {
        {s->a.x + x, s->a.y - y}, {s->b.x + x, s->b.y - y}, {s->b.x - x, s->b.y + y}, {s->a.x - x, s->a.y + y}};
    piece(v, 4, LONG_SIDES | ends);
}

static void thin_part(int n, bool closed) {
    for (int i = 0; i + 1 < n; i++) {
        if (at_border(i + 1))
            continue;

        const segment_t s = segment(stored(i), stored(i + 1));
        body(&s, START_SIDE | END_SIDE);
    }

    if (closed) {
        const segment_t s = segment(stored(n - 2), stored(n - 1));
        keep_line(&s);
    } else {
        keep_nothing();
    }
}

/* ---- dashes */
/* Where the next part of the path begins in the pattern: at "phase" if "left" is 0, otherwise with a dash of the length
   "left". This is how the original library goes on: whatever the last part ended with, its rest becomes a dash, and the
   second entry of the pattern follows. */
static PGX_THREAD_LOCAL struct dash_s {
    float phase, left, first, total;
    float scale; /* pixels per unit of the pattern, at most */
    bool ends;   /* a dash or gap ended just where the last part did */
    bool on;     /* it ended in a dash, not in a gap */
} dash;

enum dash_limits_e {
    LONG = 16384,     /* pixels: of a longer line only the visible part is divided */
    LONG_WAY = 65536, /* pixels: lengths above this need no rounding, a phase above it no steps */
    MANY = 1000,      /* periods of the phase that are walked through */
    FINEST = 64       /* 1 / pixels: a shorter pattern looks like a solid line */
};

/* The visible part of a line: whole periods are left out at its start. rest: what is missing at its end. False: there
   is nothing to divide. */
static PGX_RARE bool shorten(segment_t* s, float* length, float* rest) {
    if (!(*length * dash.scale < 1e30f))
        return false;

    float from = 0, to = 1;
    if (g.flat || pen.placed) {
        const point a = pen.placed ? s->a : moved(s->a), b = pen.placed ? s->b : moved(s->b);
        const float start[2] = {a.x, a.y}, way[2] = {b.x - a.x, b.y - a.y};
        for (int i = 0; i < 2; i++) {
            if (way[i] == 0) {
                if (fabsf(start[i]) > GUARD)
                    to = from;
                continue;
            }

            const float t = (-GUARD - start[i]) / way[i], u = (GUARD - start[i]) / way[i];
            from = pgx_i_maxf(from, pgx_i_minf(t, u));
            to = pgx_i_minf(to, pgx_i_maxf(t, u));
        }
    } else {
        to = LONG / (*length * dash.scale);
    }

    if (!(to > from))
        from = to = 0;

    const float whole = *length, skip = pgx_i_maxf(0, floorf(from * whole / dash.total) - 1) * dash.total;
    const float end = pgx_i_minf(whole, to * whole + dash.total), x = s->b.x - s->a.x, y = s->b.y - s->a.y;
    s->a = (point){s->a.x + x * (skip / whole), s->a.y + y * (skip / whole)};
    *length = end - skip;
    *rest = whole - end;

    return true;
}

/* Within a dash the original library joins only the chords of curves, except at the last corner. */
static void dash_join(const segment_t* a, const segment_t* b, bool smooth, bool last) {
    if (last || smooth)
        join(a, b, smooth || (pgx_v.join != PGX_VG_JOIN_ROUND && straight(a, b)));
}

/* The original library measures a line in whole pixels and cuts the rest of a dash to whole pixels at every corner. It
   walks along the pattern from its start, which can be before the line, in steps not longer than the line. */
static void dashed_part(int n, bool closed) {
    const uint32_t start_side = pgx_v.cap0 == PGX_VG_CAP_BUTT ? START_SIDE : 0,
                   end_side = pgx_v.cap1 == PGX_VG_CAP_BUTT ? END_SIDE : 0;
    segment_t first, before;
    size_t k = 0;
    /* position on the line, rest of the entry k */
    float at = dash.left > 0 ? 0 : -dash.phase, left = dash.left > 0 ? dash.left : pgx_v.dash[0];
    bool on = true, begins = true, goes_on = false, any = false, ends = false, reaches = false;

    /* Of a very long way before the line only the entries count, not the steps of the original library. */
    if (at < -LONG_WAY) {
        while (left <= -at) {
            at += left;
            k = (k + 1) % pgx_v.dashes;
            left = pgx_v.dash[k];
            on = !on;
        }

        left += at;
        at = 0;
    }

    for (int i = 0; i + 1 < n; i++) {
        if (at_border(i + 1)) { /* like a new part */
            if (pgx_v.dash_reset) {
                at = -dash.first;
                left = pgx_v.dash[0];
            } else if (at == 0) {
                left = ends ? pgx_v.dash[0] : left;
            }
            if (any)
                keep_dashes(&first, &before);
            k = 0;
            on = begins = true;
            goes_on = any = false;
            continue;
        }

        segment_t s = segment(stored(i), stored(i + 1));
        const float dx = s.b.x - s.a.x, dy = s.b.y - s.a.y, exact = near_length(dx, dy);
        const bool is_long = !(exact * dash.scale < LONG);
        float length = exact, rest = 0;
        point d = {dx / exact, dy / exact};
        if (is_long) {
            if (!shorten(&s, &length, &rest))
                continue;
            goes_on = false;
        } else {
            length = (float)(int)(exact + 0.5f);
            if (length == 0)
                continue;

            d = (point){dx / length, dy / length};
        }

        /* The end of the last step and what is left of the line behind it. Both have to be added up like in the
           original library: if the pattern fits exactly, the last bit decides about one more dash. */
        point here = s.a;
        float room = length;
        while (room > 0) {
            const float to = at < 0 ? at + pgx_i_minf(left, room) : pgx_i_minf(left, room), step = pgx_i_maxf(to, 0);
            const float after = room - step;
            const bool partly = room < length || after > 0, untouched = to == 0 && room == length;
            ends = left <= room;
            /* A dash that ends just where a closed path does gets no end. */
            const bool shown =
                ends && !(closed && closing == CLOSED_BY_CLOSE && !unnoticed && i + 2 == n && after <= 0);
            const point next = {here.x + d.x * step, here.y + d.y * step};
            if (on && to >= 0) {
                segment_t part = s;
                part.a = here;
                if (partly)
                    part.b = next;

                const bool empty = untouched || left == 0;
                if (!empty && partly)
                    part = segment(part.a, part.b);
                /* The pattern reached just the start of the line: a piece without length that has the same direction
                   whatever the line has, for its caps opposite to that for the join. */
                if (untouched) {
                    part.b = part.a;
                    part.n = (point){pen.hx, 0};
                    part.m = (point){-pen.hx, 0};
                }

                const bool start = begins, corner = goes_on, smooth = inside_curve(i) || inside_curve(i + 1);
                const uint32_t sides = (start ? start_side : 0) | (shown ? end_side : 0);
                if (!any)
                    first = part;
                if (pen.thin) {
                    if (!empty)
                        thin_dash(&part, sides);
                } else {
                    if (!empty)
                        body(&part, sides);
                    if (corner)
                        dash_join(&before, &part, smooth, shown);
                    if (start && any)
                        cap(part.a, &part, false, pgx_v.cap0);
                    if (shown)
                        cap(part.b, &part, true, pgx_v.cap1);
                }

                goes_on = !ends;
                begins = false;
                before = part;
                if (untouched)
                    before.n = part.m;
                any = true;
            }

            const bool was_on = on;
            here = next;
            at = pgx_i_minf(to, 0);
            left -= room;
            room = after;
            if (left < LONG_WAY)
                left = (float)(int)left;
            if (ends || left == 0) {
                /* If less than a pixel is left, the original library goes on with a gap or dash, but takes the same
                   entry again. */
                if (ends)
                    k = (k + 1) % pgx_v.dashes;
                left = pgx_v.dash[k];
                on = !on;
                begins = true;
                goes_on = false;
                ends = true;
            }

            reaches = on || was_on;
        }

        at = 0;
        if (!is_long)
            continue;

        for (rest = fmodf(rest, dash.total); rest >= left; begins = true) {
            rest -= left;
            k = (k + 1) % pgx_v.dashes;
            left = pgx_v.dash[k];
            on = !on;
        }

        left -= rest;
        goes_on = ends = false;
    }

    if (at == 0) { /* there was a line */
        dash.phase = 0;
        dash.left = ends ? 0 : left;
    }

    dash.ends = ends;
    dash.on = on;
    if (!any) {
        if (!closed && !ends && !pen.thin && !unnoticed) /* all of it is in a gap */
            kept_end();
        return;
    }

    if (pen.thin) { /* not with this dash */
        kept.first_dash = kept.first = kept.last_dash;
        keep_line(&kept.last_dash);
        return;
    }

    kept.first_dash = first;
    kept.last_dash = before;
    if (unnoticed) {
        keep_dashes(&first, &before);
        return;
    }

    kept.first = first;
    keep_line(&first);

    /* The original library joins the first dash of a closed path even if it starts elsewhere, because the path begins
       with a gap. */
    if (closed && reaches) {
        if (begins && !on) {
            cap(first.a, &first, false, pgx_v.cap0);
        } else {
            keep_dashes(&first, &before);
        }

        join(&before, &first, false);
        kept.last_dash = first;
        return;
    }

    /* Also if the path ends in a gap: then the cap gets drawn twice, which is visible with translucent colours only.
       Shapes get it even if a dash or gap ends just there. */
    if ((!ends || pen.loop) && !closed)
        cap(before.b, &before, true, pgx_v.cap1);
    cap(first.a, &first, false, pgx_v.cap0);
    if ((pen.loop || closing == CLOSED_BY_POLYGON) && reaches && n > 2) {
        join(&before, &first, false);
        kept.last_dash = first;
    }
}

/* In place of a point the original library draws the caps of the first dash it has drawn before, where that dash was,
   and in place of a closed one the corner between the first and the last one. */
static PGX_RARE void kept_start(bool dashed) {
    const segment_t* s = &kept.first;
    if (kept.shape == KEPT_LINE) {
        cap(s->a, s, false, pgx_v.cap0);
        return;
    }

    if (kept.drawn && !dashed) {
        cap_with(s->a, s, false, pgx_v.cap0, LONG_SIDES | START_SIDE);
        return;
    }

    const float h = pen.h;
    if (kept.shape == KEPT_POINT)
        cap(kept.line.a, &kept.line, false, pgx_v.cap0);
    else if (pgx_v.cap0 == PGX_VG_CAP_SQUARE)
        piece((const point[4]){{-h, 0}, {0, 0}, {0, 0}, {-h, 0}}, 4, LONG_SIDES | START_SIDE);
}

static PGX_RARE void kept_end(void) {
    const float h = pen.h;
    if (kept.shape == KEPT_LINE)
        cap(kept.line.b, &kept.line, true, pgx_v.cap1);
    else if (kept.shape == KEPT_POINT)
        cap_of_point(kept.line.a, kept.line.n.x);
    else if (pgx_v.cap1 == PGX_VG_CAP_SQUARE)
        piece((const point[4]){{0, 0}, {h, 0}, {h, 0}, {0, 0}}, 4, LONG_SIDES | END_SIDE);
}

static PGX_RARE void kept_caps(void) {
    kept_start(false);
    kept_end();
    keep_nothing();
}

static bool same_line(const segment_t* a, const segment_t* b) {
    return a->a.x == b->a.x && a->a.y == b->a.y && a->b.x == b->b.x && a->b.y == b->b.y && a->n.x == b->n.x
           && a->n.y == b->n.y;
}

static PGX_RARE void dashed_point(bool closed) {
    if (unnoticed)
        return;

    if (!closed || closing == CLOSED_BY_POLYGON) {
        if (!dash.ends)
            kept_end();

        kept.first = kept.first_dash;
        keep_line(&kept.first_dash);
        kept_start(true);
    }

    if (!closed)
        return;

    if (!(pgx_v.join == PGX_VG_JOIN_MITER && same_line(&kept.last_dash, &kept.first_dash)))
        join(&kept.last_dash, &kept.first_dash, false);
    kept.last_dash = kept.first_dash;
}

/* The corner from a to b in a path that got cut. A miter is calculated from the lines u and v, which are others there.
 */
static void cut_join(const segment_t* a, const segment_t* b, const segment_t* u, const segment_t* v, bool smooth) {
    point tip[4];
    if (!smooth && pgx_v.join == PGX_VG_JOIN_MITER) {
        if (miter(u, v, tip)) {
            piece(tip, 4, OUTER_SIDES);
            return;
        }

        smooth = true;
    }

    join(a, b, smooth);
}

/* A path that got cut. At a piece along the border the original library draws the last line before it, but keeps the
   first one until the part ends. Where a line begins after the border, it treats that as the corner behind the first
   line, which it draws if that is closer than a pixel. */
static PGX_RARE void cut_part(int n, bool closed) {
    const bool corner = closed && (!more_parts || pgx_v.exact_paths);
    const bool start = pgx_v.cap0 == PGX_VG_CAP_BUTT, end = pgx_v.cap1 == PGX_VG_CAP_BUTT;
    const uint32_t end_side = start && end ? END_SIDE : 0;
    segment_t first = {{0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}}, last = first;
    bool any = false, pending = false; /* a first line, a last one that is not drawn yet */
    bool smooth = false, more = false;
    int count = 0;

    for (int i = 1; i < n; i++) {
        if (at_border(i)) {
            if (pending)
                body(&last, end_side);
            if (count == 2)
                second_join(&first, &last, smooth, false);
            pending = false;
            count = 0;
            continue;
        }

        segment_t s = segment(stored(i - 1), stored(i));
        smooth = inside_curve(i - 1);
        if (pending) {
            body(&last, 0);
            if (straight(&last, &s))
                s.m = last.n;
            else
                cut_join(&last, &s, count == 1 ? &first : &last, &s, smooth);
        }

        if (!any) {
            first = s;
            any = true;
            count++;
            continue;
        }

        if (count == 1) {
            const float x = s.a.x - first.b.x, y = s.a.y - first.b.y;
            if (straight(&first, &s)) {
                s.m = covers(&s, first.a) ? (point){-first.n.x, -first.n.y} : first.n;
                s.a = first.b; /* even if that is somewhere else */
            } else if (smooth || x * x + y * y <= 1)
                join(&first, &s, smooth);
        }

        last = s;
        pending = more = true;
        count++;
    }

    if (!any) {
        if (!closed)
            kept_caps();
        return;
    }

    if (corner && pending)
        cut_join(&last, &first, count == 1 ? &first : &last, count == 1 ? &last : &first, count == 1 && pen.stays);
    if (pending)
        body(&last, corner ? 0 : end_side);

    uint32_t sides = 0;
    if (!corner && count == 1)
        sides = (start ? START_SIDE : 0) | (end ? END_SIDE : 0);
    else if (!corner && start && end)
        sides = START_SIDE;
    body(&first, sides);
    if (count == 2)
        second_join(&first, &last, smooth, closed);

    kept.first = first;
    if (pen.stays)
        keep_point(pen.point);
    else
        keep_line(more ? &last : &first);
    kept.drawn = true;
    if (!closed)
        kept_caps();
}

static void stroke_part(bool closed) {
    int n = pgx_v.npts;
    const bool dashed = dash.total > 0 && !pen.thin;
    if (!n || (n == 1 && !dashed && (closed || !pen.drew)) || (n == 1 && !closed && !pen.drew)) { /* only a move */
        pgx_v.npts = 0;
        if (!n || dash.total > 0)
            return;

        if (pen.drew || (closed && closing != CLOSED_BY_POLYGON))
            keep_point(stored(0));
        else if (!closed && pen.open && pen.thin)
            keep_nothing();
        else if (!closed && pen.open)
            kept_caps();
        return;
    }

    if (n == 1) { /* a point: only its caps */
        pgx_v.npts = 0;
        if (pen.thin) {
            if (!(dash.total > 0))
                keep_nothing();
            return;
        }

        if (dashed) {
            dashed_point(closed);
            return;
        }

        keep_point(stored(0));
        kept_caps();
        return;
    }

    if (closed) {
        const point a = stored(0), b = stored(n - 1);
        if (a.x != b.x || a.y != b.y) {
            if (!store(a, false))
                return;

            n = pgx_v.npts; /* not one more if it is almost the same point */
        } else if (closing != CLOSED_BY_POLYGON) {
            pen.stays = true; /* closed with a line without length */
            pen.point = a;
        }
    }

    if (dash.total > 0) {
        if (pgx_v.dash_reset) {
            dash.phase = dash.first;
            dash.left = 0;
        }

        dashed_part(n, closed && closing != CLOSED_BY_POLYGON); /* like there */
    } else if (pen.thin) {
        thin_part(n, closed);
    } else if (pen.cut) {
        cut_part(n, closed);
    } else {
        whole_part(n, closed && n > 2);
    }

    pgx_v.npts = 0;
}

/* Without vector unit the original library transforms thin lines before it divides them into chords and dashes. */
PGX_INLINE point placed(point p) {
    return pen.placed || (pen.thin && !g.quick) ? moved(p) : p;
}

static void stroke_move(point p) {
    p = placed(p);
    stroke_part(false);
    pen.open |= pen.drew;
    pen.cut = false;
    dash.on = true;
    store(p, false);
    pen.drew = false;
}

static void stroke_line(point p) {
    pen.drew = true;
    store(placed(p), false);
}

static void stroke_quad(point a, point e) {
    if (!pgx_v.npts)
        return;

    pen.drew = true;
    divide_quad(stored(pgx_v.npts - 1), placed(a), placed(e), pgx_v.quality & 1 ? 0.25f : 0.125f, 0);
    curve_ends();
}

static void stroke_cubic(point a, point b, point e) {
    if (!pgx_v.npts)
        return;

    pen.drew = true;
    divide_cubic(arc_again ? placed(arc_from) : stored(pgx_v.npts - 1), placed(a), placed(b), placed(e), 0);
    curve_ends();
}

/* with dashes it counts as a line without length */
static void stroke_blank(void) {
    pen.drew |= dash.total > 0;
    pen.open = true;
}

static void stroke_close(void) {
    stroke_part(true);
    pen.drew = pen.open = false;
}

/* A line without length, which the next caps are drawn at. */
static void stroke_closed_twice(point p) {
    if (!(dash.total > 0))
        keep_point(placed(p));
    else if (!pen.thin && dash.on)
        dashed_point(true);
    else if (!pen.thin && !unnoticed) {
        kept.first = kept.first_dash;
        keep_line(&kept.first_dash);
        kept_start(true);
        if (dash.ends)
            dashed_point(true);
    }
    pen.open = false;
}

static void stroke_border(point p) {
    if (!reserve(1))
        return;

    float* q = &pgx_v.pts[3 * pgx_v.npts++];
    p = placed(p);
    q[0] = p.x;
    q[1] = p.y;
    q[2] = BORDER;
    pen.cut = pen.drew = true;
}

static void stroke_border_close(void) {
    stroke_border(stored(0));
    stroke_close();
}

float pgx_v_stroke_grow(const float* m, float width) {
    if (pgx_v.lettering)
        width /= pgx_i_maxf(1e-6f, pgx_i_minf(row_x(m), row_y(m)));

    const float k = pgx_v.join == PGX_VG_JOIN_MITER ? pgx_i_maxf(1.5f, pgx_v.miter) : 1.5f;

    return 0.5f * width * k;
}

/* The part of the target that a translucent stroke can reach. In the original library this is a little more than the
   lines need, but long miters are cut off. */
static void stroke_frame(const float* box, const float* m, float width, float* r) {
    const float kx = pixel_along(row_x(m)), ky = pixel_along(row_y(m)), h = 0.5f * width;
    const float caps = pgx_v.cap0 != PGX_VG_CAP_BUTT || pgx_v.cap1 != PGX_VG_CAP_BUTT ? width + 1 : 0;
    const float x = pgx_i_dev.vg ? h + caps + kx : (h + caps + 1) * kx,
                y = pgx_i_dev.vg ? h + caps + ky : (h + caps + 1) * ky;

    r[0] = (float)pgx_i_floor(box[0]) - x;
    r[1] = (float)pgx_i_floor(box[1]) - y;
    r[2] = (float)pgx_i_ceil(box[2]) + x;
    r[3] = (float)pgx_i_ceil(box[3]) + y;
}

static void stroke(const pgx_v_shape* s, const float* m, float width) {
    static const sink k = {stroke_move,        stroke_line,         stroke_quad, stroke_cubic, stroke_close,
                           stroke_border,      stroke_border_close, 0,           stroke_blank, 0,
                           stroke_closed_twice};
    const bool was_placed = pen.placed;
    take_matrix(geometry(m));
    pen.placed |= cutter.matrix && !pen.thin;
    g.quick = pgx_i_dev.vg && g.flat && !g.cut;
    pen.width = width;
    pen.h = pen.hx = pen.hy = 0.5f * width;
    if (pen.placed && !pen.thin) {
        if (!cutter.matrix || cut_width(m, width) != width) {
            pen.hx *= row_x(m);
            pen.hy *= row_y(m);
        }

        if (cutter.matrix)
            pen.h = 0.5f * cut_width(m, width);
    } else if (pgx_v.lettering && !pen.thin) {
        if (g.quick) {
            pen.hx /= row_x(m);
            pen.hy /= row_y(m);
        } else {
            pen.placed = true;
        }
    }

    if (g.quick && !pen.placed)
        vertex_matrix(geometry(m));

    dash.total = dash.phase = dash.first = dash.left = 0;
    const size_t entries = pgx_v.dashes & ~(size_t)1;
    for (size_t i = 0; i < entries; i++)
        dash.total += pgx_v.dash[i];
    if (dash.total > 0) {
        dash.scale = pen.placed || (pen.thin && !g.quick) ? 1 : pgx_i_maxf(row_x(m), row_y(m));
        if (!(dash.total * dash.scale * FINEST > 1))
            dash.total = 0;

        /* A phase of more than one period is not reduced: the original library walks through it in its steps. */
        dash.phase = pgx_v.dash_phase;
        if (dash.phase < 0) { /* in this order: the last bit can decide about the place of a corner */
            const float before = -dash.phase, periods = floorf(before / dash.total);
            dash.phase = dash.total - (before - dash.total * periods);
        } else if (dash.phase > MANY * dash.total)
            dash.phase = fmodf(dash.phase, dash.total);
        dash.first = dash.phase;
        dash.ends = dash.on = true;
    }

    pgx_v.npts = 0;
    pen.open = true;
    pen.drew = pen.cut = false;
    if (!walk(s, &k))
        pgx_v_error(PGX_VG_ERR_INVALID_VERTEX_DATA);
    unnoticed = false;
    stroke_part(false);
    matrix_off();
    pen.placed = was_placed;
}

void pgx_v_add_stroke(const pgx_v_shape* s, const float* m, float width) {
    start_adding();
    stroke(s, m, width);
}

/* ------------------------------------------------------------------ a complete shape */
/* Operations of the blend mode work with the constants and textures of the user. */
static PGX_RARE void user_operands(bool lookup) {
    const uint32_t lost = pgx_i.lost;
    pgx_i.lost = g.lost;
    pgx_i_restore(PGX_LOST_CONST | PGX_LOST_TEX(3) | (lookup ? 0 : PGX_LOST_TEX(2)));
    pgx_i.lost = lost;
}

/* Without vector unit the original library sets clip rectangles of its own for the quadrants of a conical gradient, and
   for shapes that need no stencil the one of the program does not count, except for rings. */
PGX_INLINE bool clip_ignored(const pgx_v_paint* q) {
    return !pgx_i_dev.vg && q && q->type == PGX_VG_PAINT_GRAD_CONICAL && !q->exact;
}

/* paint a shape without stencil: everything up to the draw commands */
static bool start_direct(const float* box, const float* m, float grow, const pgx_v_paint* q, float alpha,
                         bool unclipped) {
    painting p;
    if (enter())
        return false;
    g.fanless = true;
    g.unclipped = unclipped;
    const bool drawn = visible(box, m, grow);
    g.unclipped = g.fanless = false;
    if (!drawn || !ready_paint(q) || !paint(q, m, alpha, &p)) {
        leave();
        return false;
    }

    if (p.lerp)
        p.rop = (uint32_t)(p.fs | p.fd << 8);             /* the ROP mixes edges with the target whatever the mode */
    if (pgx_v.blend & PGX_BLOP_SRC_PREMULT && !p.texel) { /* rounded by the GPU in the original library */
        if (!(alpha < 1))
            p.fill = scale_alpha(q->color, pgx_i_minf(1, q->opacity));
        else if (q->plain)
            p.fill = (p.fill & 0xff000000u) | (scale_all(q->color, alpha) & 0xffffffu);
        p.premultiply = p.fill >> 24 != 255;
    }

    p.rop |= pgx_v.blend & TARGET_KEYS;
    const bool modulate = p.texel && p.modulate;
    if (pgx_v.blend & OPERATIONS && !(modulate && pgx_v.blend & PGX_BLOP_SRC_PREMULT)) {
        user_operands(p.lookup);
        if (!p.texel && !(alpha < 1))
            p.fill = scale_alpha(q->color, pgx_i_minf(1, q->opacity));
        if (modulate) /* instead of the colour of the user */
            pgx_i_set(PGX_REG_CONST(1), p.color);
        pgx_i_foreign_blend(pgx_v.blend | (p.lookup ? PGX_BLOP_LUT : 0)
                                | (modulate ? PGX_BLOP_MODULATE_RGB | PGX_BLOP_MODULATE_A : 0),
                            p.texel ? PGX_TEX1 : PGX_NOTEX);
    } else {
        constants(p.color);
        if (modulate && pgx_v.blend & PGX_BLOP_SRC_CKEY) {
            pgx_i_set(PGX_REG_CONST(2), pgx_i.constant[2]);
            p.keyed = true;
        }

        paint_program(&p, 0, 0);
    }

    if (modulate && (p.fs >= (int)PGX_BF_CONSTCOLOR || p.fd >= (int)PGX_BF_CONSTCOLOR))
        pgx_i_set(PGX_REG_ROP_COLOR, p.color); /* the original library takes the opacity for it */
    if (!p.texel)
        pgx_i_set(PGX_REG_DRAW_COLOR, p.fill);
    matrix_off();
    take_matrix(m);
    g.quick = false;

    return true;
}

/* Lines not wider than a pixel: one pixel wide, with less alpha. The vector unit draws lines and curves like that
   itself. */
static bool thin_quads(void) {
    return pen.outline && (g.direct || !g.aa);
}

static point thin_place(point p) {
    return thin_quads() ? moved(p) : p;
}

static void thin_move(point p) {
    g.p = g.start = thin_place(p);
}

static void thin_to(point p) {
    const point from = g.p;
    g.p = p;
    if (!thin_quads()) {
        float_piece((const point[2]){from, p}, 2, PGX_DRAW_THIN_LINE | g.aa);
        return;
    }

    /* Straight lines of shapes are quads as in the original library, unless they are smooth and go through the stencil.
     */
    const float dx = p.x - from.x, dy = p.y - from.y, l = pgx_i_len(dx, dy);
    if (!(l > 0))
        return;

    const float nx = -0.5f * dy / l, ny = 0.5f * dx / l;
    float v[24] = {from.x + nx, from.y + ny, p.x + nx, p.y + ny, p.x - nx, p.y - ny, from.x - nx, from.y - ny};
    place(v, 4, g.aa);
}

static void thin_line(point p) {
    thin_to(thin_place(p));
}

static void thin_quad(point a, point e) {
    a = thin_place(a);
    e = thin_place(e);
    const point v[3] = {g.p, a, e};
    float_piece(v, 3, PGX_DRAW_THIN_QUADRATIC | g.aa);
    g.p = e;
}

static void thin_cubic(point a, point b, point e) {
    a = thin_place(a);
    b = thin_place(b);
    e = thin_place(e);
    const point v[4] = {g.p, a, b, e};
    float_piece(v, 4, PGX_DRAW_THIN_CUBIC | g.aa);
    g.p = e;
}

static void thin_border(point p) {
    g.p = thin_place(p);
}

static void thin_border_close(void) {
    g.p = g.start;
}

static void thin_close(void) {
    if (g.p.x != g.start.x || g.p.y != g.start.y)
        thin_to(g.start);
}

static void add_thin(const pgx_v_shape* s, const float* m) {
    static const sink k = {thin_move,   thin_line,         thin_quad, thin_cubic, thin_close,
                           thin_border, thin_border_close, 0,         0,          0};
    if (pgx_i_dev.vg && !pgx_v.dashes && !g.cut && affine(m)) {
        take_matrix(geometry(m));
        if (!thin_quads())
            vertex_matrix(geometry(m));
        if (!walk(s, &k))
            pgx_v_error(PGX_VG_ERR_INVALID_VERTEX_DATA);
        matrix_off();
        return;
    }

    pen.thin = true;
    pen.placed = pen.outline; /* a single line: it is transformed before it is divided */
    stroke(s, m, 1);
    pen.thin = pen.placed = false;
}

/* Programs of strokes that need no stencil. The pieces are painted one over the other, and the ROP only smoothes their
   edges. The colour is already multiplied by its alpha if the mode asks for that; like in the original library, that
   happens again here unless the mode is "source over". */
static void direct_program(uint32_t mode, bool opaque) {
    const uint32_t fs = mode & 15, fd = mode >> 8 & 15;
    const bool again = mode & PGX_BLOP_SRC_PREMULT && (fs != PGX_BF_ONE || fd != PGX_BF_INVSRCALPHA);
    const uint32_t premultiply = HI(C_MAD, 0, 0, 1, ZERO, 0, A_COPY, 0, 0, 0, 0);
    pgx_word w[3];
    int n = 0, source = 0, fc, fa;

    pgx_i_set(PGX_REG_ROP, 1);
    if (opaque || (fd == PGX_BF_ZERO && fs == PGX_BF_ONE)) {
        w[n++] = (pgx_word){LO_OUT, HI_END | (again ? premultiply : HI_R0)};
        pgx_i_code(CODE(pgx_i_program(w, n)));
        return;
    }

    if (fs == PGX_BF_ONE && fd == PGX_BF_INVSRCALPHA) { /* nearly always */
        static const pgx_word over = {LO_OUT, HI_END | HI(1, 1, 0, 3, 0, 0, 2, 1, 4, 0, 0)};
        pgx_i_code(CODE_PRELOAD(0, 1, 1) | CODE(pgx_i_program(&over, 1)));
        return;
    }

    if (again)
        w[n++] = (pgx_word){LO_IDLE, premultiply};
    if (fs != PGX_BF_ONE) {
        pgx_i_factor(fs, 0, 1, &fc, &fa);
        w[n++] = (pgx_word){LO_IDLE, HI(1, 0, fc & 15, fc >> 4, 4, 2, 3, 0, fa, 0, 2)}; /* r2 = source * factor */
        source = 2;
    }

    pgx_i_factor(fd, 0, 1, &fc, &fa);
    /* + target * factor */
    w[n++] = (pgx_word){LO_OUT, HI_END | HI(1, 1, fc & 15, fc >> 4, source, 0, 2, 1, fa, source, 0)};
    pgx_i_code(CODE_PRELOAD(0, 1, 1) | CODE(pgx_i_program(w, n)));
}

/* The original library paints one colour without stencil if the lines are thin, or if it does no harm that pieces
   overlap. alpha: of a thin line. False: it needs the stencil. */
/* Does a rectangle in the coordinates of the path lie beside what can be drawn? */
static PGX_RARE bool beside(const float* r, const float* m, float margin) {
    const float w = 0.5f * (r[2] - r[0]), h = 0.5f * (r[3] - r[1]);
    const point c = apply(m, r[0] + w, r[1] + h);
    const float x = fabsf(m[0]) * w + fabsf(m[1]) * h + margin, y = fabsf(m[3]) * w + fabsf(m[4]) * h + margin;

    return c.x + x <= (float)pgx_i.clip[0] || c.y + y <= (float)pgx_i.clip[1]
           || c.x - x >= (float)pgx_i_min(pgx_i.clip[2], pgx_i.tex[0].w)
           || c.y - y >= (float)pgx_i_min(pgx_i.clip[3], pgx_i.tex[0].h);
}

/* The original library decides with the frame of the line and a margin of three pixels whether a line is visible, so
   long miters can be missing at the border. Near it that decides here too. */
static PGX_RARE bool visible_at_border(const float* box, const float* m, float width, bool found) {
    float frame[4];
    stroke_frame(box, m, width, frame);
    if (beside(frame, m, 3))
        return false;

    const float pixel = pixel_along(pgx_i_minf(row_x(m), row_y(m)));

    return found || visible(frame, m, 4 * pixel);
}

static bool stroke_directly(const pgx_v_shape* s, const float* box, const float* m, float width, const pgx_v_paint* q,
                            bool thin_line, float alpha) {
    if (!q || q->type != PGX_VG_PAINT_COLOR || pgx_v.masking)
        return false;

    uint32_t colour = scale_alpha(q->color, pgx_i_minf(1, q->opacity));
    const bool opaque = colour >> 24 == 255;
    const uint32_t mode = pgx_v.blend & (0xf0fu | PGX_BLOP_SRC_PREMULT);
    if (!thin_line && pgx_v.blend != PGX_BL_SRC && !(opaque && (mode & 0xf0f) == PGX_BL_SRC_OVER))
        return false;
    if (enter())
        return true;

    g.fanless = thin_line;
    g.lines = thin_line && pgx_i_dev.vg && !pgx_v.dashes;
    bool drawn = q->opacity > 0;
    if (drawn) {
        drawn = visible(box, geometry(m), pgx_v_stroke_grow(m, width));
        if ((!drawn || !g.inside) && !pgx_v.exact_thin && !cutter.matrix && affine(m))
            drawn = visible_at_border(box, m, thin_line ? width / alpha : width, drawn);
    }

    g.fanless = g.lines = false;
    if (!drawn) {
        leave();
        return true;
    }

    if (mode & PGX_BLOP_SRC_PREMULT)
        colour = scale_rgb(colour);
    if (thin_line)
        colour = scale_all(colour, alpha);
    pgx_i_set(PGX_REG_CONST(0), 0); /* the programs take their zero from here */
    pgx_i_set(PGX_REG_DRAW_COLOR, colour);
    pgx_i_set(PGX_REG_MATMULT, PGX_MATMULT_TRANSLATE);
    if (pgx_v.blend & (OPERATIONS | TARGET_KEYS) && (mode & 0xf0f) != PGX_BL_SRC_OVER) {
        user_operands(false);
        pgx_i_foreign_blend(pgx_v.blend | PGX_BLOP_NO_USE_ROPBL, PGX_NOTEX);
    } else
        direct_program(mode, opaque && !thin_line && (mode & 0xf0f) == PGX_BL_SRC_OVER);
    matrix_off();
    if (thin_line)
        add_thin(s, m);
    else
        stroke(s, m, width);
    leave_drawn(q, true);

    return true;
}

/* errors of one drawing function; before it began, there were those in old */
static uint32_t result(uint32_t old) {
    if (pgx_i.cl && pgx_i.cl->flags & PGX_CL_FULL)
        pgx_v.error |= PGX_VG_ERR_CL_FULL;
    const uint32_t e = pgx_v.error;
    pgx_v.error |= old;

    if (e & PGX_VG_ERR_NO_RADIAL_ENABLED) { /* from the next shape on it is a colour like any other */
        g.reported->type = PGX_VG_PAINT_COLOR;
        g.reported->plain = false;
    }

    return e & ~PGX_VG_ERR_NO_RADIAL_ENABLED; /* only pgx_vg_get_error() tells that */
}

/* Like the original library, paths that reach beyond the range of the GPU are refused unless the program has enabled
   large coordinates. There is a margin around the path, which is wider at the sides. */
#define RANGE_MIN (-511.0f)
#define RANGE_MAX 1535.0f

static PGX_THREAD_LOCAL bool far_shape; /* only so far away that it is drawn like a path, and never refused */

static PGX_RARE bool refused(const float* r) {
    if (r[2] <= 0 || r[3] <= 0 || r[0] >= (float)pgx_v.w || r[1] >= (float)pgx_v.h)
        return false; /* not visible, which is no error */
    if (pgx_v.cut_large && (pgx_v.cut_alloc || pgx_v.cut_buffer)) {
        cutter.due = true;
        return false;
    }

    pgx_v_error(pgx_v.cut_large ? PGX_VG_ERR_BAD_BUFFER : PGX_VG_ERR_COORDS_OUT_OF_RANGE);

    return true;
}

/* false for boxes that are not numbers, from a matrix with scale 0 */
static bool beyond(const float* r) {
    return r[0] < RANGE_MIN || r[1] < RANGE_MIN || r[2] > RANGE_MAX || r[3] > RANGE_MAX;
}

/* the box of the original library around a shape on the screen: x0, y0, x1, y1 */
static void screen_box(const float* box, const float* m, uint8_t rule, float width, float* r) {
    float grow = 0.5f, x = 4, y = 1;
    if (rule == PGX_VG_STROKE) {
        grow = 0.5f * width;
        if (pgx_v.cap0 != PGX_VG_CAP_BUTT || pgx_v.cap1 != PGX_VG_CAP_BUTT)
            grow += width + 1;
    }

    const bool upright = m[1] == 0 && m[3] == 0;
    float grow_y = grow;
    if (!upright || m[0] != 1 || m[4] != 1 || m[2] != 0 || m[5] != 0) {
        const float kx = pixel_along(upright ? fabsf(m[0]) : row_x(m)),
                    ky = pixel_along(upright ? fabsf(m[4]) : row_y(m));
        x = 4 * kx;
        y = 4 * ky;
        if (!pgx_i_dev.vg) {
            grow_y = grow * ky;
            grow *= kx;
        }
    }

    const float b[4] = {(float)pgx_i_floor(box[0]) - grow - x, (float)pgx_i_floor(box[1]) - grow_y - y,
                        (float)pgx_i_ceil(box[2]) + grow + x, (float)pgx_i_ceil(box[3]) + grow_y + y};
    for (int i = 0; i < 2; i++) {
        const float* n = m + 3 * i;
        const float u0 = n[0] * b[0], u1 = n[0] * b[2], v0 = n[1] * b[1], v1 = n[1] * b[3];
        r[i] = pgx_i_minf(u0, u1) + pgx_i_minf(v0, v1) + n[2];
        r[2 + i] = pgx_i_maxf(u0, u1) + pgx_i_maxf(v0, v1) + n[2];
    }
}

/* Saves the exact calculation for nearly everything: is the box within the range with more than enough room around it?
 */
static bool well_within(const float* box, const float* m, uint8_t rule, float width) {
    const float a = fabsf(m[0]), b = fabsf(m[1]), c = fabsf(m[3]), d = fabsf(m[4]);
    if (!(b <= 8 * (c + d) && c <= 8 * (a + b)))
        return false;

    const float line = rule == PGX_VG_STROKE ? 1.5f * width + 2 : 2, room = 70 + (17 + a + b + c + d) * line;
    const float w = 0.5f * (box[2] - box[0]), h = 0.5f * (box[3] - box[1]), x = box[0] + w, y = box[1] + h;
    const float cx = m[0] * x + m[1] * y + m[2], cy = m[3] * x + m[4] * y + m[5];
    const float ex = a * w + b * h, ey = c * w + d * h, middle = 0.5f * (RANGE_MIN + RANGE_MAX);

    const float most = RANGE_MAX - middle - room;

    return fabsf(cx - middle) + ex < most && fabsf(cy - middle) + ey < most;
}

static bool out_of_range(const float* box, const float* m, uint8_t rule, float width) {
    if (well_within(box, m, rule, width) || !affine(m))
        return false;
    if ((m[0] == 0 && m[1] == 0) || (m[3] == 0 && m[4] == 0))
        return false; /* nothing is visible */

    float r[4];
    screen_box(box, m, rule, width, r);

    return beyond(r) && refused(r);
}

/* See fill_nowhere(): then something lies outside of the box, which shows in the pixels right at it. */
PGX_INLINE bool begins_empty(const pgx_v_shape* s) {
    return !pgx_i_dev.vg && s->ns && (s->seg[0] & PGX_VG_PRIM_MASK) >= PGX_VG_PRIM_POLYGON && !cutter.matrix && s->nd
           && s->data[0] < 2;
}

PGX_INLINE void draw(const pgx_v_shape* s, const float* box, const float* m, const pgx_v_paint* q, uint8_t rule) {
    float width = pgx_v.width;
    if (rule == PGX_VG_STROKE) {
        float alpha = 1;
        bool thin_line = false;
        if (!pgx_v.exact_thin) {
            thin_line = cutter.matrix ? thin_line_width(m, width, &alpha) : pgx_v_thin(m, width, &alpha);
        } else {
            const float k = (pgx_v.lettering ? 1 : pgx_v_scale(m)) * width;
            if (k <= 1 && k > 0) { /* as wide as a pixel, with less alpha */
                alpha = k;
                width /= k;
            }
        }

        if ((alpha < 1 && !thin_line) || !stroke_directly(s, box, m, width, q, thin_line, alpha)) {
            const bool cut_off = !pgx_v.exact_thin && affine(m);
            float frame[4];
            if (cut_off)
                stroke_frame(box, geometry(m), cutter.matrix ? cut_width(m, width) : width, frame);

            if (pgx_v_begin(cut_off ? frame : box, geometry(m), cut_off ? 0 : pgx_v_stroke_grow(m, width), q,
                            PGX_VG_STROKE)) {
                start_adding();
                if (thin_line)
                    add_thin(s, m);
                else
                    stroke(s, m, width);
                pgx_v_end(PGX_VG_STROKE, q, m, pgx_v.exact_thin || (thin_line && q->plain) ? alpha : 1);
            }
        }
    } else if (pgx_v_begin(box, geometry(m), begins_empty(s) ? 1 / pgx_v_scale(m) : 0, q, rule)) {
        pgx_v_add_fill(s, geometry(m));
        pgx_v_end(rule, q, m, 1);
    }
}

/* A path beyond the range of the GPU, see the cutter */
static PGX_RARE void draw_cut(const pgx_v_shape* s, const float* m, const pgx_v_paint* q, uint8_t rule) {
    const float half = 0.5f * pgx_v.width;
    float box[4];

    cutter.matrix = m;
    cutter.low = half - 507;
    cutter.high = 1531 - half;
    if (pgx_v_bounds(s, box))
        draw(s, box, m, q, rule);
    else
        pgx_v_error(PGX_VG_ERR_INVALID_VERTEX_DATA);
    cutter.matrix = 0;
}

uint32_t pgx_v_draw(const pgx_v_shape* s, const float* box, const float* m, const pgx_v_paint* q, uint8_t rule) {
    const bool far_away = far_shape;
    far_shape = false;

    if (pgx_v.blend & PGX_BLOP_SRC_CKEY && q && q->type == PGX_VG_PAINT_COLOR && q->color == pgx_i.constant[2])
        return 0;

    uint32_t old = pgx_v.error;
    pgx_v.error = 0;
    cutter.due = false;
    if (!pgx_v.lettering && !far_away && out_of_range(box, m, rule, pgx_v.width))
        return result(old);

    if (cutter.due && !pgx_v.exact_paths)
        draw_cut(s, m, q, rule);
    else
        draw(s, box, m, q, rule);

    return result(old);
}

/* Shapes without stencil, in the pieces of the original library */
typedef enum shape_kind_e {
    SHAPE_DISC,
    SHAPE_CIRCLE,
    SHAPE_ELLIPSE,
    SHAPE_ROUNDED,
    SHAPE_RING,
    SHAPE_QUAD,
    SHAPE_FRAME,
    SHAPE_OUTLINE
} shape_kind_t;

static PGX_THREAD_LOCAL struct shape_s {
    shape_kind_t kind;
    float x, y, w, h; /* the middle of round shapes, the upper left corner of a rounded rectangle */
    float rx, ry;
    float from, to; /* angles of a ring */
    float width;
    uint8_t cap0, cap1;
    const point* corners;    /* of a quad */
    const pgx_v_shape* path; /* of an outline */
    const float* matrix;
    bool thin;
    bool closed; /* ring */
} shape;

#define ROUND                                                                                                          \
    0.55228f /* where the control points of a quarter of a circle are, with the digits of the original library */

/* a quarter of an ellipse from a to e, seen from its middle o; c: the corner of the rectangle around it */
static void quarter(point o, point a, point c, point e) {
    const float k = ROUND;
    const point b = {a.x + k * (c.x - a.x), a.y + k * (c.y - a.y)}, d = {e.x + k * (c.x - e.x), e.y + k * (c.y - e.y)};
    point m = moved(o);
    const point p0 = moved(a), p1 = moved(b), p2 = moved(d), p3 = moved(e);

    if (pgx_i_dev.vg) {
        uint32_t* w = pgx_i_room(22);
        if (!w)
            return;

        if (shape.kind == SHAPE_ELLIPSE) /* the original library cuts the centre to whole numbers only here */
            m = (point){(float)(int)m.x, (float)(int)m.y};

        w[0] = PGX_REG_FAN_X + 0x21cu; /* the same as a float */
        w[1] = pgx_i_bits(m.x);
        w[2] = PGX_REG_FAN_Y + 0x204u;
        w[3] = pgx_i_bits(m.y);
        w = float_vertex(w + 4, 0, p0);
        w = float_vertex(w, 1, p1);
        w = float_vertex(w, 2, p2);
        w = float_vertex(w, 3, p3);
        w[0] = PGX_CMD_HOLD | PGX_REG_DRAW_CMD;
        w[1] = PGX_DRAW_FAN_CUBIC | (g.aa & PGX_AA_E0);
        pgx_i_end(w + 2);
        return;
    }

    fan_to_start(m);
    halve_cubic(p0, p1, p2, p3, 0);
}

static void ellipse_pieces(void) {
    const point o = {shape.x, shape.y};
    const float x0 = o.x - shape.rx, x1 = o.x + shape.rx, y0 = o.y - shape.ry, y1 = o.y + shape.ry;
    const point right = {x1, o.y}, bottom = {o.x, y1}, left = {x0, o.y}, top = {o.x, y0};

    quarter(o, right, (point){x1, y1}, bottom);
    quarter(o, bottom, (point){x0, y1}, left);
    quarter(o, left, (point){x0, y0}, top);
    quarter(o, top, (point){x1, y0}, right);
}

static void rounded_pieces(void) {
    const float x0 = shape.x, x1 = x0 + shape.rx, x3 = x0 + shape.w, x2 = x3 - shape.rx;
    const float y0 = shape.y, y1 = y0 + shape.ry, y3 = y0 + shape.h, y2 = y3 - shape.ry;
    const point a = {x1, y1}, b = {x2, y1}, c = {x2, y2}, d = {x1, y2}; /* the middles of the corners */
    const point top[4] = {{x1, y0}, {x2, y0}, b, a}, right[4] = {{x3, y1}, {x3, y2}, c, b};
    const point bottom[4] = {{x2, y3}, {x1, y3}, d, c}, left[4] = {{x0, y2}, {x0, y1}, a, d};
    const point middle_[4] = {a, b, c, d};

    quarter(a, left[1], (point){x0, y0}, top[0]);
    piece(top, 4, PGX_AA_E0);
    quarter(b, top[1], (point){x3, y0}, right[0]);
    piece(right, 4, PGX_AA_E0);
    quarter(c, right[1], (point){x3, y3}, bottom[0]);
    piece(bottom, 4, PGX_AA_E0);
    quarter(d, bottom[1], (point){x0, y3}, left[0]);
    piece(left, 4, PGX_AA_E0);
    piece(middle_, 4, 0);
}

/* outline of a rectangle: the sides, then the corners, whatever joins have been set */
static void frame_pieces(void) {
    const float h = 0.5f * shape.width, x0 = shape.x, y0 = shape.y, x1 = x0 + shape.w, y1 = y0 + shape.h;
    const float l = x0 - h, li = x0 + h, ri = x1 - h, r = x1 + h, t = y0 - h, ti = y0 + h, bi = y1 - h, b = y1 + h;
    const point v[8][4] = {{{li, t}, {ri, t}, {ri, ti}, {li, ti}}, {{r, ti}, {r, bi}, {ri, bi}, {ri, ti}},
                           {{ri, b}, {li, b}, {li, bi}, {ri, bi}}, {{l, bi}, {l, ti}, {li, ti}, {li, bi}},
                           {{l, ti}, {l, t}, {li, t}, {li, ti}},   {{ri, t}, {r, t}, {r, ti}, {ri, ti}},
                           {{r, bi}, {r, b}, {ri, b}, {ri, bi}},   {{li, b}, {l, b}, {l, bi}, {li, bi}}};

    for (int i = 0; i < 8; i++)
        piece(v[i], 4, i < 4 ? LONG_SIDES : PGX_AA_E0 | PGX_AA_E1);
}

static void ring_cap(float angle, int kind, bool end) {
    const float h = 0.5f * pgx_i_maxf(shape.width, 1), co = pgx_cos(angle), si = pgx_sin(angle);
    const point p = {shape.x + shape.rx * co, shape.y + shape.rx * si};
    const segment_t s = {.a = p, .b = p, .d = {-si, co}, .n = {-si * h, co * h}};
    pen.h = h;
    pen.width = 2 * h;
    pen.placed = true; /* the middle already is */
    cap(p, &s, end, kind);
    pen.placed = false;
}

/* Where there is a cap, the end of the ring is not smooth. */
static void ring_pieces(void) {
    const bool start = shape.cap0 == PGX_VG_CAP_BUTT, end = shape.cap1 == PGX_VG_CAP_BUTT;

    if (shape.cap0 == PGX_VG_CAP_ROUND)
        ring_cap(shape.from, shape.cap0, false);
    if (shape.closed)
        pgx_i_arc(shape.x, shape.y, shape.rx, shape.width, shape.from, shape.to, start, end, g.aa != 0);
    if (shape.cap1 == PGX_VG_CAP_ROUND)
        ring_cap(shape.to, shape.cap1, true);
    if (!shape.closed && shape.to > shape.from)
        pgx_i_arc(shape.x, shape.y, shape.rx, shape.width, shape.from, shape.to, start, end, g.aa != 0);
}

/* A conical gradient has its own matrix in each quadrant, so the ring is divided there. The original library takes the
   number of parts from the angle, and the last part is missing if the ring touches one quadrant more. The exact conical
   gradient does not have that. */
static void ring_quadrants(const pgx_v_paint* q, bool closed) {
    const bool start = shape.cap0 == PGX_VG_CAP_BUTT, end = shape.cap1 == PGX_VG_CAP_BUTT;
    int quadrant = pgx_i_floor(shape.from / 90);
    float from = shape.from;

    quadrant_matrix(q, quadrant & 3);
    if (shape.cap0 == PGX_VG_CAP_ROUND)
        ring_cap(from, shape.cap0, false);

    const float span = shape.to - shape.from;
    int parts = closed ? 5 : pgx_i_ceil(span / 90);
    if (span >= 270 && from != 90 * (float)quadrant)
        parts++;

    for (int n = parts; n > 0 && from < shape.to; n--) {
        const float to = pgx_i_minf(90 * (float)(quadrant + 1), shape.to);
        quadrant_matrix(q, quadrant & 3);
        pgx_i_arc(shape.x, shape.y, shape.rx, shape.width, from, to, start, end, g.aa != 0);
        from = to;
        quadrant++;
    }

    if (shape.cap1 != PGX_VG_CAP_ROUND)
        return;

    quadrant_matrix(q, pgx_i_floor(shape.to / 90) & 3);
    ring_cap(shape.to, shape.cap1, true);
}

static bool only_moves(const float* m) {
    return m[0] == 1 && m[1] == 0 && m[3] == 0 && m[4] == 1;
}

static void shape_pieces(void) {
    const point p = {shape.x + g.m[2], shape.y + g.m[5]};

    switch (shape.kind) {
    case SHAPE_DISC:
        pgx_i_plain_disc(p.x, p.y, shape.rx, g.aa != 0);
        break;
    case SHAPE_CIRCLE:
        pgx_i_ring(p.x, p.y, shape.rx, shape.width, g.aa != 0);
        break;
    case SHAPE_ELLIPSE:
        ellipse_pieces();
        break;
    case SHAPE_ROUNDED:
        rounded_pieces();
        break;
    case SHAPE_RING:
        ring_pieces();
        break;
    case SHAPE_FRAME:
        frame_pieces();
        break;
    case SHAPE_OUTLINE:
        pen.outline = true;
        if (shape.thin)
            add_thin(shape.path, shape.matrix);
        else {
            pen.placed = !only_moves(shape.matrix);
            /* an ellipse; a rounded rectangle has a line there */
            pen.seamless = shape.path->ns > 2 && shape.path->seg[2] == PGX_VG_PRIM_BEZIER_CUBIC;
            stroke(shape.path, shape.matrix, shape.width);
            pen.placed = pen.seamless = false;
        }

        pen.outline = false;
        break;
    case SHAPE_QUAD:
        piece(shape.corners, 4, PGX_AA_ALL);
        break;
    }
}

static uint32_t draw_shape(const float* box, const float* m, float grow, const pgx_v_paint* q, float alpha) {
    const uint32_t old = pgx_v.error;
    pgx_v.error = 0;
    if (!start_direct(box, m, grow, q, alpha, shape.kind != SHAPE_RING && clip_ignored(q)))
        return result(old);

    g.direct = true;
    g.linked = g.inverting = false;
    if (q->type != PGX_VG_PAINT_GRAD_CONICAL)
        shape_pieces();
    else if (shape.kind == SHAPE_RING)
        ring_quadrants(q, shape.closed);
    else
        draw_quadrants(q, shape_pieces);
    g.direct = false;

    leave_drawn(q, true);

    return result(old);
}

static bool one_colour_only(const pgx_v_paint* q) {
    return q->type == PGX_VG_PAINT_COLOR || q->plain;
}

static bool paints_directly(const float* m, const pgx_v_paint* q, const float* box) {
    if (pgx_v.masking_shapes || !affine(m) || !q || (q->type == PGX_VG_PAINT_GRAD_CONICAL && q->exact))
        return false;

    /* no coordinates that would have to be cut */
    const float w = 0.5f * (box[2] - box[0]), h = 0.5f * (box[3] - box[1]), x = box[0] + w, y = box[1] + h;
    const float far_x = fabsf(m[0] * x + m[1] * y + m[2]) + fabsf(m[0]) * w + fabsf(m[1]) * h;
    const float far_y = fabsf(m[3] * x + m[4] * y + m[5]) + fabsf(m[3]) * w + fabsf(m[4]) * h;

    far_shape = !(far_x < GUARD && far_y < GUARD);

    return !far_shape;
}

static bool direct(const float* m, const pgx_v_paint* q, const float* box) {
    return pgx_v.rule != PGX_VG_STROKE && paints_directly(m, q, box);
}

/* Colours of gradients and textures are only multiplied by their alpha behind the stencil, except in rectangles. */
static bool premultiplies(const pgx_v_paint* q) {
    return q->type != PGX_VG_PAINT_COLOR && pgx_v.blend & PGX_BLOP_SRC_PREMULT;
}

/* The best quality goes through the stencil for all but rectangles. So does everything in the original library as long
   as there is a dash pattern, although only strokes use it. */
static bool fills_directly(const float* m, const pgx_v_paint* q, const float* box) {
    return !pgx_v.dashes && !(pgx_v.quality & PGX_VG_QUALITY_MAXIMUM) && !premultiplies(q) && direct(m, q, box);
}

static void round_shape(shape_kind_t kind, float x, float y, float rx, float ry) {
    shape.kind = kind;
    shape.x = x;
    shape.y = y;
    shape.rx = rx;
    shape.ry = ry;
}

uint32_t pgx_vg_draw_path(PGX_VG_PATH_HANDLE path, PGX_VG_PAINT_HANDLE paint_) {
    const pgx_v_path* p = path;
    float m[9];
    if (!p || !paint_)
        return pgx_v_error(PGX_VG_ERR_BAD_HANDLE);
    if (!p->s.ns || !p->s.nd) /* the original library has no name for this either */
        return pgx_v_error(PGX_VG_ERR_INVALID_VERTEX_DATA | (p->s.ns ? 0 : PGX_VG_ERR_DRAW_OUT_OF_BOUNDS));

    pgx_v_total(p->m, m);
    if (pgx_v.perspective && m[8] > 0 && m[8] != 1) {
        const float k = 1 / m[8]; /* the same picture; the width of lines is taken from the first two rows */
        for (int i = 0; i < 9; i++)
            m[i] *= k;
        m[8] = 1;
    }

    return pgx_v_draw(&p->s, p->box, m, paint_, pgx_v.rule);
}

uint32_t pgx_vg_draw_path_perspective(PGX_VG_PATH_HANDLE path, PGX_VG_PAINT_HANDLE paint) {
    pgx_v.perspective = true;
    const uint32_t error = pgx_vg_draw_path(path, paint);
    pgx_v.perspective = false;

    return error;
}

/* Outlines of the shapes with their own functions need the stencil only for a translucent colour that would be mixed
   twice where pieces overlap. */
static bool translucent(const pgx_v_paint* q) {
    return q->opacity < 0.999f || (q->type == PGX_VG_PAINT_COLOR && q->color >> 24 != 255);
}

static bool strokes_directly(const float* m, const pgx_v_paint* q, const float* box, bool overlaps, bool* thin,
                             float* alpha) {
    if (pgx_v.exact_thin || (overlaps && premultiplies(q)) || !q)
        return false;

    *thin = thin_line_width(m, pgx_v.width, alpha);
    if (!*thin)
        *alpha = 1;

    /* The original library does not lower the alpha of gradients and textures for thin lines here. */
    if (q->type != PGX_VG_PAINT_COLOR && !q->plain)
        *alpha = 1;

    const bool clear = translucent(q);
    if (*thin && clear && overlaps && pgx_v.blend & (OPERATIONS | TARGET_KEYS) && q->type == PGX_VG_PAINT_COLOR
        && (pgx_v.blend & 0xf0f) == PGX_BL_SRC_OVER)
        return false; /* the operations do not act then, like for a path */

    return ((*thin && !(clear && overlaps && pgx_v.blend & PGX_BLOP_SRC_PREMULT)) || !overlaps || !clear
            || (pgx_v.blend & 0xf0f) != PGX_BL_SRC_OVER)
           && paints_directly(m, q, box);
}

/* The outline of a shape as a path, for dashes. It ends at its start, but is not closed. */
static uint32_t draw_dashed_outline(const pgx_v_shape* s, const float* box, const float* m, const pgx_v_paint* q) {
    pen.loop = true;
    const uint32_t error = pgx_v_draw(s, box, m, q, PGX_VG_STROKE);
    pen.loop = false;

    return error;
}

/* A path that is the outline of one of the shapes. Without stencil the original library uses the join only at the start
   of a rounded rectangle, as everything else meets without corners, and it transforms the points before it divides the
   curves. */
static uint32_t draw_outline(const pgx_v_shape* s, const float* box, const float* m, const pgx_v_paint* q,
                             bool overlaps) {
    float alpha;
    if (!strokes_directly(m, q, box, overlaps, &shape.thin, &alpha))
        return pgx_v_draw(s, box, m, q, PGX_VG_STROKE);

    shape.kind = SHAPE_OUTLINE;
    shape.path = s;
    shape.matrix = m;
    shape.width = pgx_v.width;

    return draw_shape(box, m, pgx_v_stroke_grow(m, pgx_v.width), q, alpha);
}

/* Lines are the only shape without stencil for which the original library checks the range, and it does so without
   their width. */
static bool line_refused(const float* box, const float* m, point a, point b) {
    const float r[4] = {pgx_i_minf(a.x, b.x), pgx_i_minf(a.y, b.y), pgx_i_maxf(a.x, b.x), pgx_i_maxf(a.y, b.y)};

    if (!beyond(r))
        return false;

    float seen[4];
    screen_box(box, m, PGX_VG_STROKE, pgx_v.width, seen);

    return refused(seen);
}

uint32_t pgx_vg_draw_line(float x1, float y1, float x2, float y2, pgx_matrix3x3_t m, PGX_VG_PAINT_HANDLE q) {
    static const uint8_t seg[2] = {PGX_VG_PRIM_MOVE, PGX_VG_PRIM_LINE};
    const float d[4] = {x1, y1, x2, y2},
                box[4] = {pgx_i_minf(x1, x2), pgx_i_minf(y1, y2), pgx_i_maxf(x1, x2), pgx_i_maxf(y1, y2)};
    const pgx_v_shape s = {seg, 2, d, 4, 1, 1, 0, 0};
    float t[9];
    if (!q)
        return pgx_v_error(PGX_VG_ERR_BAD_HANDLE);

    pgx_v_total(m ? &m[0][0] : 0, t);

    /* With other ends the original library takes it for any other path. */
    if (pgx_v.cap0 != PGX_VG_CAP_BUTT || pgx_v.cap1 != PGX_VG_CAP_BUTT)
        return draw_dashed_outline(&s, box, t, q);

    if (line_refused(box, t, apply(t, x1, y1), apply(t, x2, y2)))
        return pgx_v.cut_large ? PGX_VG_ERR_BAD_BUFFER : PGX_VG_ERR_COORDS_OUT_OF_RANGE;

    return draw_outline(&s, box, t, q, false);
}

uint32_t pgx_vg_draw_rect(float x, float y, float w, float h, pgx_matrix3x3_t m, PGX_VG_PAINT_HANDLE q) {
    static const uint8_t seg[5] = {PGX_VG_PRIM_MOVE, PGX_VG_PRIM_HLINE, PGX_VG_PRIM_VLINE, PGX_VG_PRIM_HLINE,
                                   PGX_VG_PRIM_CLOSE};
    const float d[5] = {x, y, x + w, y + h, x}, box[4] = {x, y, x + w, y + h};
    const pgx_v_shape s = {seg, 5, d, 5, 1, 1, 0, 0};
    float t[9];
    if (!q)
        return pgx_v_error(PGX_VG_ERR_BAD_HANDLE);
    if (!(w > 0) || !(h > 0))
        return pgx_v_error(PGX_VG_ERR_INVALID_ARGUMENTS);

    pgx_v_total(m ? &m[0][0] : 0, t);
    if (!pgx_v.dashes && direct(t, q, box)) {
        const point v[4] = {{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}};
        shape.kind = SHAPE_QUAD;
        shape.corners = v;
        return draw_shape(box, t, 0, q, 1);
    }

    if (pgx_v.rule == PGX_VG_STROKE && !pgx_v.dashes && paints_directly(t, q, box)) {
        float alpha = 1;
        const bool thin = thin_line_width(t, pgx_v.width, &alpha);
        round_shape(SHAPE_FRAME, x, y, 0, 0);
        shape.w = w;
        shape.h = h;
        shape.width = pgx_v.width;
        return draw_shape(box, t, 0.5f * shape.width + 1, q, thin && one_colour_only(q) ? alpha : 1);
    }

    if (pgx_v.dashes) {
        static const uint8_t around[5] = {PGX_VG_PRIM_MOVE, PGX_VG_PRIM_HLINE, PGX_VG_PRIM_VLINE, PGX_VG_PRIM_HLINE,
                                          PGX_VG_PRIM_VLINE};
        const float e[6] = {x, y, x + w, y + h, x, y};
        const pgx_v_shape o = {around, 5, e, 6, 1, 1, 0, 0};
        const uint8_t join = pgx_v.join;
        pgx_v.join = PGX_VG_JOIN_MITER; /* rectangles always have corners */
        const uint32_t error =
            pgx_v.rule == PGX_VG_STROKE ? draw_dashed_outline(&o, box, t, q) : pgx_v_draw(&o, box, t, q, pgx_v.rule);
        pgx_v.join = join;
        return error;
    }

    const uint8_t join = pgx_v.join;
    const float miter = pgx_v.miter;
    pgx_v.join = PGX_VG_JOIN_MITER;
    pgx_v.miter = 2;
    const uint32_t error = pgx_v_draw(&s, box, t, q, pgx_v.rule);
    pgx_v.join = join;
    pgx_v.miter = miter;

    return error;
}

uint32_t pgx_vg_draw_rounded_rect(float x, float y, float w, float h, float rx, float ry, pgx_matrix3x3_t m,
                                  PGX_VG_PAINT_HANDLE q) {
    float t[9];
    if (!q)
        return pgx_v_error(PGX_VG_ERR_BAD_HANDLE);
    if (!(w > 0) || !(h > 0))
        return pgx_v_error(PGX_VG_ERR_INVALID_ARGUMENTS);

    rx = pgx_i_minf(fabsf(rx), 0.5f * w);
    ry = pgx_i_minf(fabsf(ry), 0.5f * h);
    if (rx <= 0 || ry <= 0)
        return pgx_vg_draw_rect(x, y, w, h, m, q);

    const float box[4] = {x, y, x + w, y + h};
    pgx_v_total(m ? &m[0][0] : 0, t);
    if (fills_directly(t, q, box)) {
        shape.kind = SHAPE_ROUNDED;
        shape.x = x;
        shape.y = y;
        shape.w = w;
        shape.h = h;
        shape.rx = rx;
        shape.ry = ry;
        return draw_shape(box, t, 0, q, 1);
    }

    static const uint8_t seg[9] = {PGX_VG_PRIM_MOVE,         PGX_VG_PRIM_BEZIER_CUBIC, PGX_VG_PRIM_HLINE,
                                   PGX_VG_PRIM_BEZIER_CUBIC, PGX_VG_PRIM_VLINE,        PGX_VG_PRIM_BEZIER_CUBIC,
                                   PGX_VG_PRIM_HLINE,        PGX_VG_PRIM_BEZIER_CUBIC, PGX_VG_PRIM_CLOSE};
    const float kx = ROUND * rx, ky = ROUND * ry, xr = x + w, yb = y + h, x1 = x + rx, x2 = x + (w - rx), y1 = y + ry,
                y2 = y + (h - ry);
    const float d[29] = {x,  y1, x,       y1 - ky, x1 - kx, y,  x1, y,  x2,      x2 + kx, y, xr,      y1 - ky, xr, y1,
                         y2, xr, y2 + ky, x2 + kx, yb,      x2, yb, x1, x1 - kx, yb,      x, y2 + ky, x,       y2};
    const pgx_v_shape s = {seg, 9, d, 29, 1, 1, 0, 0};
    if (pgx_v.dashes) {
        /* dashes begin at the upper side */
        static const uint8_t from_top[9] = {
            PGX_VG_PRIM_MOVE,         PGX_VG_PRIM_HLINE,        PGX_VG_PRIM_BEZIER_CUBIC,
            PGX_VG_PRIM_VLINE,        PGX_VG_PRIM_BEZIER_CUBIC, PGX_VG_PRIM_HLINE,
            PGX_VG_PRIM_BEZIER_CUBIC, PGX_VG_PRIM_VLINE,        PGX_VG_PRIM_BEZIER_CUBIC};
        const float e[30] = {x1,      y,       x2,      x2 + kx, y,  xr,      y1 - ky, xr,      y1, y2,
                             xr,      y2 + ky, x2 + kx, yb,      x2, yb,      x1,      x1 - kx, yb, x,
                             y2 + ky, x,       y2,      y1,      x,  y1 - ky, x1 - kx, y,       x1, y};
        const pgx_v_shape o = {from_top, 9, e, 30, 1, 1, 0, 0};
        return pgx_v.rule == PGX_VG_STROKE ? draw_dashed_outline(&o, box, t, q) : pgx_v_draw(&o, box, t, q, pgx_v.rule);
    }

    if (pgx_v.rule == PGX_VG_STROKE)
        return draw_outline(&s, box, t, q, true);

    return pgx_v_draw(&s, box, t, q, pgx_v.rule);
}

static uint32_t ellipse(float cx, float cy, float rx, float ry, const float* m, const pgx_v_paint* q) {
    /* from the right end clockwise, which matters for dashes */
    static const uint8_t seg[6] = {PGX_VG_PRIM_MOVE,         PGX_VG_PRIM_BEZIER_CUBIC, PGX_VG_PRIM_BEZIER_CUBIC,
                                   PGX_VG_PRIM_BEZIER_CUBIC, PGX_VG_PRIM_BEZIER_CUBIC, PGX_VG_PRIM_CLOSE};
    const float kx = ROUND * rx, ky = ROUND * ry, box[4] = {cx - rx, cy - ry, cx + rx, cy + ry};
    const float d[26] = {cx + rx, cy,      cx + rx, cy + ky, cx + kx, cy + ry, cx,      cy + ry, cx - kx,
                         cy + ry, cx - rx, cy + ky, cx - rx, cy,      cx - rx, cy - ky, cx - kx, cy - ry,
                         cx,      cy - ry, cx + kx, cy - ry, cx + rx, cy - ky, cx + rx, cy};
    const pgx_v_shape s = {seg, 6, d, 26, 1, 1, 0, 0};

    if (fills_directly(m, q, box)) {
        round_shape(SHAPE_ELLIPSE, cx, cy, rx, ry);
        return draw_shape(box, m, 0, q, 1);
    }

    if (pgx_v.rule == PGX_VG_STROKE) {
        const pgx_v_shape open = {seg, 5, d, 26, 1, 1, 0, 0};
        return pgx_v.dashes ? draw_dashed_outline(&open, box, m, q) : draw_outline(&s, box, m, q, true);
    }

    return pgx_v_draw(&s, box, m, q, pgx_v.rule);
}

uint32_t pgx_vg_draw_ellipse(float cx, float cy, float rx, float ry, pgx_matrix3x3_t m, PGX_VG_PAINT_HANDLE q) {
    float t[9];
    if (!q)
        return pgx_v_error(PGX_VG_ERR_BAD_HANDLE);
    if (!(rx > 0) || !(ry > 0))
        return pgx_v_error(PGX_VG_ERR_INVALID_ARGUMENTS);

    pgx_v_total(m ? &m[0][0] : 0, t);

    return ellipse(cx, cy, rx, ry, t, q);
}

uint32_t pgx_vg_draw_circle(float cx, float cy, float r, pgx_matrix3x3_t m, PGX_VG_PAINT_HANDLE paint_) {
    const pgx_v_paint* q = paint_;
    float t[9], alpha = 1;
    if (!q)
        return pgx_v_error(PGX_VG_ERR_BAD_HANDLE);
    if (!(r > 0))
        return pgx_v_error(PGX_VG_ERR_INVALID_ARGUMENTS);

    pgx_v_total(m ? &m[0][0] : 0, t);
    if (!only_moves(t))
        return ellipse(cx, cy, r, r, t, q);

    const float box[4] = {cx - r, cy - r, cx + r, cy + r};
    if (fills_directly(t, q, box)) {
        round_shape(SHAPE_DISC, cx, cy, r, r);
        return draw_shape(box, t, 0, q, 1);
    }

    bool thin;
    const bool clear = translucent(q) && (pgx_v.blend & 0xf0f) == PGX_BL_SRC_OVER;
    if (pgx_v.rule == PGX_VG_STROKE && !pgx_v.dashes && !clear && strokes_directly(t, q, box, true, &thin, &alpha)) {
        round_shape(SHAPE_CIRCLE, cx, cy, r, r);
        shape.width = pgx_v.width;
        return draw_shape(box, t, 0.5f * pgx_i_maxf(shape.width, 1), q, alpha);
    }

    return ellipse(cx, cy, r, r, t, q);
}

/* Is the gap of a ring not wider than its line? For the original library it is closed then. */
static bool ring_closed(float r, float width, float span) {
    return span >= 360 || (span > 180 && 2 * r * pgx_sin(0.5f * (360 - span)) <= pgx_i_maxf(width, 1));
}

/* The original library reports an arc whose ends are the same point, but only if it takes that point for visible. */
static PGX_RARE uint32_t arc_without_length(const float* t, point p, int cap0, int cap1) {
    const float around[4] = {p.x, p.y, p.x, p.y};
    float frame[4];
    if (out_of_range(around, t, PGX_VG_STROKE, pgx_v.width))
        return pgx_v.error;

    const uint8_t old0 = pgx_v.cap0, old1 = pgx_v.cap1;
    pgx_v.cap0 = (uint8_t)cap0;
    pgx_v.cap1 = (uint8_t)cap1;
    stroke_frame(around, t, pgx_i_maxf(pgx_v.width, 1), frame);
    pgx_v.cap0 = old0;
    pgx_v.cap1 = old1;
    if (beside(frame, t, 0))
        return 0;

    return pgx_v_error(PGX_VG_ERR_INVALID_ARC_DATA);
}

static uint32_t ring_on(const float* t, float cx, float cy, float r, float a0, float a1, const pgx_v_paint* q, int cap0,
                        int cap1) {
    float alpha;
    if (!q)
        return pgx_v_error(PGX_VG_ERR_BAD_HANDLE);

    const float width = pgx_v.width;
    /* the inner side does not pass the centre */
    r = pgx_i_maxf(r, 0.5f * pgx_i_maxf(width, 1));
    const float box[4] = {cx - r, cy - r, cx + r, cy + r};

    /* one turn on, like in the original library, whose sums round like this */
    const float from = a0 + 360;
    a1 = a1 < a0 ? from : a1 > from ? from + 360 : a1 + 360;
    a0 = from;
    const float span = a1 - a0;
    const bool simple = !(pgx_v.quality & PGX_VG_QUALITY_MAXIMUM) && cap0 != PGX_VG_CAP_SQUARE
                        && cap1 != PGX_VG_CAP_SQUARE && pgx_v.dashes < 2;

    shape.closed = ring_closed(r, width, span);

    if ((simple || shape.closed) && only_moves(t) && paints_directly(t, q, box)) {
        round_shape(SHAPE_RING, cx + t[2], cy + t[5], r, r);
        shape.from = a0;
        shape.to = pgx_i_maxf(a0, a1); /* backwards there are only the caps */
        shape.width = width;
        shape.cap0 = (uint8_t)cap0;
        shape.cap1 = (uint8_t)cap1;
        /* like there */
        if (!pgx_v_thin(t, width, &alpha) || !one_colour_only(q) || pgx_v.rule != PGX_VG_STROKE)
            alpha = 1;
        return draw_shape(box, t, width + 1, q, alpha);
    }

    if (!(a1 > a0)) {
        far_shape = false;

        return arc_without_length(t, (point){cx + r * pgx_cos(a0), cy + r * pgx_sin(a0)}, cap0, cap1);
    }

    /* An arc is given by its ends. If they are almost the same point, it needs another one in between. */
    const bool whole = span > 359;
    const float middle = whole ? a0 + 180 : a1;
    const uint8_t kind = span > 180 && !whole ? PGX_VG_PRIM_LCWARC : PGX_VG_PRIM_SCWARC;
    const uint8_t seg[4] = {PGX_VG_PRIM_MOVE, kind, PGX_VG_PRIM_SCWARC, PGX_VG_PRIM_CLOSE};
    const float d[12] = {cx + r * pgx_cos(a0),     cy + r * pgx_sin(a0),     r, r, 0,
                         cx + r * pgx_cos(middle), cy + r * pgx_sin(middle), r, r, 0,
                         cx + r * pgx_cos(a1),     cy + r * pgx_sin(a1)};
    if (d[0] == d[5] && d[1] == d[6]) /* so short that it got lost in the last digits */
        return arc_without_length(t, (point){d[0], d[1]}, cap0, cap1);

    const size_t parts = span >= 360 ? 4 : whole ? 3 : 2;
    const pgx_v_shape s = {seg, parts, d, whole ? 12 : 7, 1, 1, 0, 0};

    const uint8_t old0 = pgx_v.cap0, old1 = pgx_v.cap1;
    float around[4];
    pgx_v_bounds(&s, around);
    pgx_v.cap0 = (uint8_t)cap0;
    pgx_v.cap1 = (uint8_t)cap1;
    const uint32_t e = pgx_v_draw(&s, around, t, q, PGX_VG_STROKE);
    pgx_v.cap0 = old0;
    pgx_v.cap1 = old1;

    return e;
}

static uint32_t ring(float cx, float cy, float r, float a0, float a1, const pgx_v_paint* q, int cap0, int cap1) {
    /* A ring has no matrix of its own, and the original library then leaves out the global one. A locked paint gets the
       matrix of the shape that was drawn before the ring. */
    const bool global = pgx_v.has_global;
    pgx_v.has_global = false;
    ring_paint = pgx_v.last;

    /* The original library brings only the start into the range of one turn: from 370 to 380 degrees is all but 10. */
    if (fabsf(a0) >= 360)
        a0 -= (float)(int)(a0 / 360) * 360;

    const uint32_t e = ring_on(identity, cx, cy, r, a0, a1, q, cap0, cap1);
    ring_paint = 0;
    pgx_v.has_global = global;

    return e;
}

uint32_t pgx_vg_draw_ring_transformed(float cx, float cy, float r, float a0, float a1, pgx_matrix3x3_t m,
                                      PGX_VG_PAINT_HANDLE q) {
    float t[9];
    pgx_v_total(m ? &m[0][0] : 0, t);

    return ring_on(t, cx, cy, r, a0, a1, q, pgx_v.cap0, pgx_v.cap1);
}

uint32_t pgx_vg_draw_ring(float cx, float cy, float r, float a0, float a1, PGX_VG_PAINT_HANDLE q) {
    return ring(cx, cy, r, a0, a1, q, pgx_v.cap0, pgx_v.cap1);
}

uint32_t pgx_vg_draw_ring_generic(float cx, float cy, float r, float a0, float a1, PGX_VG_PAINT_HANDLE q,
                                  uint8_t caps) {
    int c = caps ? PGX_VG_CAP_ROUND : PGX_VG_CAP_BUTT;

    return ring(cx, cy, r, a0, a1, q, c, c);
}

/* ------------------------------------------------------------------ start */
static void defaults(void) {
    pgx_v.rule = PGX_VG_FILL_EVEN_ODD;
    pgx_v.width = 1;
    pgx_v.miter = 4;
    pgx_v.blend = PGX_BL_SRC_OVER | PGX_BLOP_SRC_PREMULT;
    pgx_v.grad_size = PGX_VG_GRAD_QUALITY_FASTER;
    pgx_v.grad_accurate = false;
    pgx_i_copy9(pgx_v.last, identity);
    pgx_v.font_scale = 1;
}

static void drop_stencil(void) {
    if (pgx_v.own_stencil && pgx_v.stencil.base_virt)
        pgx_buffer_destroy(&pgx_v.stencil);
    memset(&pgx_v.stencil, 0, sizeof pgx_v.stencil);
    pgx_v.own_stencil = pgx_v.ready = false;
}

void pgx_vg_bind_stencil_prealloc(int width, int height, pgx_buffer_t bo) {
    drop_stencil();
    width = (width + 3) & ~3;
    height = (height + 3) & ~3;
    if (width <= 0 || height <= 0 || width > 0x7ffc || height > 0x7ffc) {
        pgx_v_error(PGX_VG_ERR_INVALID_STENCIL_SIZE);
        return;
    }

    if (!bo.base_virt || (bo.size && bo.size < width * height)) {
        pgx_v_error(PGX_VG_ERR_BAD_BUFFER);
        return;
    }

    pgx_v.stencil = bo;
    pgx_v.w = width;
    pgx_v.h = height;
    pgx_v.ready = true;
}

void pgx_vg_bind_stencil_pool(int width, int height, int pool) {
    drop_stencil();
    int w = (width + 3) & ~3, h = (height + 3) & ~3;
    if (width <= 0 || height <= 0 || w > 0x7ffc || h > 0x7ffc) {
        pgx_v_error(PGX_VG_ERR_INVALID_STENCIL_SIZE);
        return;
    }

    pgx_buffer_t b = pgx_buffer_create_pool(pool, w * h);
    if (b.base_virt)
        pgx_buffer_flush(&b); /* nothing in the data cache may be written over it later */
    pgx_vg_bind_stencil_prealloc(width, height, b);
    pgx_v.own_stencil = pgx_v.ready;
}

void pgx_vg_bind_stencil(int width, int height) {
    pgx_vg_bind_stencil_pool(width, height, 0);
}

void pgx_vg_thread_init(void) {
    memset(&pgx_v, 0, sizeof pgx_v);
    defaults();
}

void pgx_vg_init_stencil_pool(int width, int height, int pool) {
    pgx_vg_deinit();
    defaults();
    pgx_vg_bind_stencil_pool(width, height, pool);
}

void pgx_vg_init_stencil_prealloc(int width, int height, pgx_buffer_t bo) {
    pgx_vg_deinit();
    defaults();
    pgx_vg_bind_stencil_prealloc(width, height, bo);
}

void pgx_vg_init(int width, int height) {
    pgx_vg_init_stencil_pool(width, height, 0);
}

void pgx_vg_reinit(void) {
    pgx_i_forget();
}

void pgx_vg_deinit(void) {
    drop_stencil();
    if (pgx_v.dist.base_virt)
        pgx_buffer_destroy(&pgx_v.dist);
    if (pgx_v.cover.base_virt)
        pgx_buffer_destroy(&pgx_v.cover);
    if (pgx_v.pts)
        pgx_host_free(pgx_v.pts);
    pgx_vg_grad_destroy(pgx_v.tsvg_grad);
    memset(&pgx_v, 0, sizeof pgx_v);
}

/* ------------------------------------------------------------------ settings */
uint32_t pgx_vg_set_global_matrix(pgx_matrix3x3_t m) {
    if (!m)
        return pgx_v_error(PGX_VG_ERR_INVALID_ARGUMENTS);

    pgx_i_copy9(pgx_v.global, &m[0][0]);
    pgx_v.has_global = true;
    return 0;
}

void pgx_vg_reset_global_matrix(void) {
    pgx_v.has_global = false;
}

void pgx_vg_set_fill_rule(uint8_t r) {
    if (r > PGX_VG_FILL_NON_ZERO)
        pgx_v_error(PGX_VG_ERR_INVALID_FILL_RULE);
    else
        pgx_v.rule = r;
}

void pgx_vg_set_blend(uint32_t blend) {
    pgx_v.blend = blend;
}

void pgx_vg_set_quality(uint8_t quality) {
    pgx_v.quality = quality;
}

void pgx_vg_stroke_set_width(float width) {
    if (!(width > 0))
        pgx_v_error(PGX_VG_ERR_INVALID_STROKE_WIDTH);
    else
        pgx_v.width = width;
}

void pgx_vg_stroke_set_cap_style(uint8_t a, uint8_t b) {
    if (a >= PGX_VG_CAP_MAX || b >= PGX_VG_CAP_MAX) {
        pgx_v_error(PGX_VG_ERR_INVALID_CAP_STYLE);
        return;
    }

    pgx_v.cap0 = a;
    pgx_v.cap1 = b;
}

void pgx_vg_stroke_set_join_style(uint8_t j) {
    if (j >= PGX_VG_JOIN_MAX)
        pgx_v_error(PGX_VG_ERR_INVALID_JOIN_STYLE);
    else
        pgx_v.join = j;
}

void pgx_vg_set_exact_thin_lines(int enable) {
    pgx_v.exact_thin = enable != 0;
}

void pgx_vg_set_exact_paths(int enable) {
    pgx_v.exact_paths = enable != 0;
}

void pgx_vg_stroke_set_miter_limit(float l) {
    pgx_v.miter = l;
}

void pgx_vg_stroke_set_dash_pattern(const float* pattern, size_t n) {
    pgx_v.dashes = 0;
    if (!pattern)
        return;

    for (size_t i = 0; i < n; i++)
        if (!(pattern[i] >= 0 && pattern[i] < 1e30f)) {
            pgx_v_error(PGX_VG_ERR_INVALID_ARGUMENTS);
            return;
        }
    pgx_v.dash = pattern;
    pgx_v.dashes = n & ~(size_t)1;

    /* A single length is that of the dashes and of the gaps. */
    if (n == 1) {
        pgx_v.dash_pair[0] = pgx_v.dash_pair[1] = pattern[0];
        pgx_v.dash = pgx_v.dash_pair;
        pgx_v.dashes = 2;
    }
}

void pgx_vg_stroke_set_dash_phase(float phase) {
    if (fabsf(phase) < 1e30f)
        pgx_v.dash_phase = phase;
    else
        pgx_v_error(PGX_VG_ERR_INVALID_ARGUMENTS);
}

void pgx_vg_stroke_reset_dash_phase(uint8_t enable) {
    pgx_v.dash_reset = enable != 0;
}

void pgx_vg_masking(uint8_t masking) {
    pgx_v.masking = masking != 0;
    pgx_v.masking_shapes = false;
}

void pgx_vg_masking_all(uint8_t masking) {
    pgx_v.masking = pgx_v.masking_shapes = masking != 0;
}

uint32_t pgx_vg_set_mask(pgx_img_obj_t* mask) {
    pgx_v.mask = 0; /* an unusable one replaces the old one, too */
    if (!mask)
        return pgx_v_error(PGX_VG_ERR_INVALID_MASKING_OBJ);

    switch (mask->format) {
    case PGX_A1:
    case PGX_A2:
    case PGX_A4:
    case PGX_A8:
        pgx_v.mask = mask;
        return 0;
    default:
        return pgx_v_error(PGX_VG_ERR_INVALID_MASKING_FORMAT);
    }
}

uint32_t pgx_vg_set_mask_any_order(pgx_img_obj_t* mask) {
    if (!mask || (mask->format != PGX_A1LE && mask->format != PGX_A2LE && mask->format != PGX_A4LE))
        return pgx_vg_set_mask(mask);

    pgx_v.mask = mask;

    return 0;
}

void pgx_vg_set_mask_translation(float x, float y) {
    pgx_v.mask_x = x;
    pgx_v.mask_y = y;
}

void pgx_vg_enable_radial_gradients(int enable) {
    pgx_v.radial_table = enable != 0;
}

void pgx_vg_handle_large_coords(uint8_t enable, uint8_t alloc) {
    pgx_v.cut_large = enable != 0;
    pgx_v.cut_alloc = enable && alloc;
}

uint32_t pgx_vg_bind_clip_coords_buffer(void* segs, uint32_t ns, void* data, uint32_t nd) {
    if (!segs || !data)
        return PGX_VG_ERR_BAD_BUFFER;
    if (!ns || !nd)
        return PGX_VG_ERR_INVALID_ARGUMENTS;

    pgx_v.cut_buffer = true;

    return 0;
}

uint32_t pgx_vg_bind_clip_coords_buf(void* segs, uint32_t ns, void* data, uint32_t nd) {
    (void)segs;
    (void)ns;
    (void)data;
    (void)nd;

    return pgx_v_error(PGX_VG_ERR_BAD_BUFFER); /* whatever it gets, as in the original library */
}

void pgx_vg_unbind_clip_coords_buf(void) {
    pgx_v.cut_buffer = false;
}

void* pgx_vg_get_context(void) {
    return &pgx_v;
}

const pgx_buffer_t* pgx_vg_get_lut(void) {
    return pgx_v.lut;
}

const pgx_buffer_t* pgx_vg_get_stencil(void) {
    return &pgx_v.stencil;
}

void pgx_vg_get_coord_limits(float* a, float* b) {
    if (a)
        *a = -1e9f;
    if (b)
        *b = 1e9f;
}

/* ------------------------------------------------------------------ objects */
PGX_VG_PATH_HANDLE pgx_vg_path_create(void) {
    pgx_v_path* p = pgx_i_alloc(sizeof *p);
    if (p)
        pgx_vg_path_clear(p);
    return p;
}

void pgx_vg_path_destroy(PGX_VG_PATH_HANDLE p) {
    if (p)
        pgx_host_free(p);
}

void pgx_vg_path_clear(PGX_VG_PATH_HANDLE path) {
    pgx_v_path* p = path;
    if (!p) {
        pgx_v_error(PGX_VG_ERR_BAD_HANDLE);
        return;
    }

    p->s.seg = 0;
    p->s.ns = 0;
    p->s.data = 0;
    p->s.nd = 0;
    p->s.sx = 1;
    p->s.sy = 1;
    p->s.ox = 0;
    p->s.oy = 0;
    p->box[0] = p->box[1] = p->box[2] = p->box[3] = 0;
    pgx_i_copy9(p->m, identity);
}

void pgx_vg_path_set_shape_and_bbox(PGX_VG_PATH_HANDLE path, const size_t ns, const uint8_t* seg, const size_t nd,
                                    const float* data, const float* bbox) {
    pgx_v_path* p = path;
    if (!p) {
        pgx_v_error(PGX_VG_ERR_BAD_HANDLE);
        return;
    }

    if (!seg || (!data && nd)) {
        pgx_v_error(PGX_VG_ERR_INVALID_ARGUMENTS);
        return;
    }

    p->s.seg = seg;
    p->s.ns = ns;
    p->s.data = data;
    p->s.nd = nd;
    if (bbox) {
        p->box[0] = bbox[0];
        p->box[1] = bbox[1];
        p->box[2] = bbox[2];
        p->box[3] = bbox[3];
    } else if (!pgx_v_bounds(&p->s, p->box) && nd) /* without data that is an error when it is drawn */
        pgx_v_error(PGX_VG_ERR_INVALID_VERTEX_DATA);
}

void pgx_vg_path_set_shape(PGX_VG_PATH_HANDLE path, const size_t ns, const uint8_t* seg, const size_t nd,
                           const float* data) {
    pgx_vg_path_set_shape_and_bbox(path, ns, seg, nd, data, 0);
}

void pgx_vg_path_set_matrix(PGX_VG_PATH_HANDLE path, pgx_matrix3x3_t m) {
    pgx_v_path* p = path;
    if (!p) {
        pgx_v_error(PGX_VG_ERR_BAD_HANDLE);
        return;
    }

    pgx_i_copy9(p->m, m ? &m[0][0] : identity);
}

void pgx_vg_path_get_bbox(PGX_VG_PATH_HANDLE path, float* min_x, float* min_y, float* max_x, float* max_y) {
    const pgx_v_path* p = path;
    if (!p) {
        pgx_v_error(PGX_VG_ERR_BAD_HANDLE);
        return;
    }

    if (!p->s.ns) { /* an empty rectangle */
        *min_x = *min_y = 65535;
        *max_x = *max_y = -65535;
        return;
    }

    *min_x = (float)pgx_i_floor(p->box[0]);
    *min_y = (float)pgx_i_floor(p->box[1]);
    *max_x = (float)pgx_i_ceil(p->box[2]);
    *max_y = (float)pgx_i_ceil(p->box[3]);
}

uint32_t pgx_vg_verify_path(PGX_VG_PATH_HANDLE path) {
    const pgx_v_path* p = path;
    if (!p)
        return PGX_VG_ERR_BAD_HANDLE;

    for (size_t i = 0; i < p->s.nd; i++)
        if ((pgx_i_bits(p->s.data[i]) & 0x7fffffffu) > 0x7f800000u)
            return PGX_VG_ERR_INVALID_ARGUMENTS;

    return 0;
}

void pgx_v_paint_init(pgx_v_paint* q) {
    q->type = PGX_VG_PAINT_COLOR;
    q->plain = false;
    q->wrap = 0;
    q->grad = 0;
    q->g[0] = q->g[1] = q->g[2] = q->g[3] = 0;
    q->tex = q->indices = 0;
    q->locked = q->exact = false; /* the header of the original library says locked, but it is not */
    q->color = 0xff000000u;
    q->opacity = 1;
    pgx_i_copy9(q->tm, identity);
}

#define PAINT                                                                                                          \
    pgx_v_paint* q = paint_;                                                                                           \
    if (!q) {                                                                                                          \
        pgx_v_error(PGX_VG_ERR_BAD_HANDLE);                                                                            \
        return;                                                                                                        \
    }

PGX_VG_PAINT_HANDLE pgx_vg_paint_create(void) {
    pgx_v_paint* q = pgx_i_alloc(sizeof *q);
    if (q)
        pgx_v_paint_init(q);
    return q;
}

void pgx_vg_paint_destroy(PGX_VG_PAINT_HANDLE q) {
    if (q)
        pgx_host_free(q);
}

void pgx_vg_paint_clear(PGX_VG_PAINT_HANDLE paint_) {
    PAINT pgx_v_paint_init(q);
}

void pgx_vg_paint_set_type(PGX_VG_PAINT_HANDLE paint_, uint8_t type) {
    PAINT if (type > PGX_VG_PAINT_GRAD_CONICAL) pgx_v_error(PGX_VG_ERR_INVALID_PAINT_TYPE);
    else {
        q->plain = type == PGX_VG_PAINT_GRAD_RADIAL && !pgx_i_dev.radial && !pgx_v.radial_table;
        q->type = type;
    }
}

void pgx_vg_paint_lock_tran_to_path(PGX_VG_PAINT_HANDLE paint_, int locked) {
    PAINT q->locked = locked != 0;
}

void pgx_vg_paint_set_paint_color(PGX_VG_PAINT_HANDLE paint_, uint32_t rgba) {
    PAINT q->color = rgba;
}

void pgx_vg_paint_set_opacity(PGX_VG_PAINT_HANDLE paint_, float o) {
    PAINT if (!(o >= 0 && o <= 1)) pgx_v_error(PGX_VG_ERR_INVALID_OPACITY);
    else q->opacity = o;
}

void pgx_vg_paint_set_stroke_width(PGX_VG_PAINT_HANDLE paint_, float w) {
    PAINT pgx_vg_stroke_set_width(w);
}

void pgx_vg_paint_set_tex_matrix(PGX_VG_PAINT_HANDLE paint_, pgx_matrix3x3_t m) {
    PAINT pgx_i_copy9(q->tm, m ? &m[0][0] : identity);
}

void pgx_vg_paint_set_tex(PGX_VG_PAINT_HANDLE paint_, pgx_img_obj_t* tex) {
    PAINT q->tex = tex;
    q->indices = 0;
}

void pgx_vg_paint_set_lut_tex(PGX_VG_PAINT_HANDLE paint_, pgx_img_obj_t* palette, pgx_img_obj_t* indices) {
    PAINT
    if (!palette || !indices) {
        pgx_v_error(PGX_VG_ERR_BAD_HANDLE);
        return;
    }

    switch (indices->format) {
    case PGX_L8:
    case PGX_L4:
    case PGX_L2:
    case PGX_L1:
    case PGX_L4LE:
    case PGX_L2LE:
    case PGX_L1LE:
        q->tex = palette;
        q->indices = indices;
        break;
    default:
        pgx_v_error(PGX_VG_ERR_INVALID_LUT_IDX_FORMAT);
    }
}

static void set_gradient(void* paint_, void* grad, float a, float b, float c, float d, int mode) {
    PAINT
    q->grad = grad;
    q->g[0] = a;
    q->g[1] = b;
    q->g[2] = c;
    q->g[3] = d;
    q->wrap = (uint8_t)(mode & 0xf);
    q->exact = false;
}

void pgx_vg_paint_set_grad_linear(PGX_VG_PAINT_HANDLE q, PGX_VG_GRAD_HANDLE grad, float x0, float y0, float x1,
                                  float y1, pgx_tex_mode_t mode) {
    set_gradient(q, grad, x0, y0, x1, y1, mode);
}

void pgx_vg_paint_set_grad_conical(PGX_VG_PAINT_HANDLE q, PGX_VG_GRAD_HANDLE grad, float cx, float cy,
                                   pgx_tex_mode_t mode) {
    set_gradient(q, grad, cx, cy, 0, 0, mode);
}

void pgx_vg_paint_set_grad_conical_exact(PGX_VG_PAINT_HANDLE paint_, PGX_VG_GRAD_HANDLE grad, float cx, float cy,
                                         pgx_tex_mode_t mode) {
    set_gradient(paint_, grad, cx, cy, 0, 0, mode);
    if (paint_)
        ((pgx_v_paint*)paint_)->exact = true;
}

void pgx_vg_paint_set_grad_radial(PGX_VG_PAINT_HANDLE q, PGX_VG_GRAD_HANDLE grad, float x, float y, float r,
                                  pgx_tex_mode_t mode) {
    set_gradient(q, grad, x, y, r, r, mode);
}

void pgx_vg_paint_set_grad_radial2(PGX_VG_PAINT_HANDLE q, PGX_VG_GRAD_HANDLE grad, float x, float y, float rx, float ry,
                                   pgx_tex_mode_t mode) {
    set_gradient(q, grad, x, y, rx, ry, mode);
}

void pgx_vg_set_grad_quality(uint32_t quality, uint8_t algo) {
    pgx_v.grad_size = quality < 2 ? 2 : quality > PGX_V_GRAD_MOST ? PGX_V_GRAD_MOST : (int)quality;
    pgx_v.grad_accurate = algo == PGX_VG_GRAD_ACCURATE_ALGO;
}

PGX_VG_GRAD_HANDLE pgx_vg_grad_create(void) {
    return pgx_i_alloc(sizeof(pgx_v_grad));
}

void pgx_vg_grad_destroy(PGX_VG_GRAD_HANDLE grad) {
    pgx_v_grad* q = grad;
    if (!q)
        return;

    for (int i = 0; i < 4; i++) {
        if (pgx_v.lut == &q->bos[i])
            pgx_v.lut = 0;
        if (q->bos[i].base_virt)
            pgx_buffer_destroy(&q->bos[i]);
    }

    pgx_host_free(q);
}

/* The table of a gradient that has not been used yet, for what the next one leaves out */
static PGX_RARE void table_before(pgx_v_grad* q) {
    if (!q->changed || !q->n || !pgx_i.cl || enter())
        return;

    for (int i = 0; i < 4; i++)
        g.clip[i] = pgx_i.clip[i];
    table(q, false);
    leave();
}

/* The original library uses the stops between 0 and 1. If one is smaller than the one before, whether used or not, or
   if none is left, the gradient goes from black to white. */
static void take_stops(pgx_v_grad* q, int n, const float* stops, const pgx_color_var_t* colors, bool accurate) {
    static const pgx_color_var_t black = {0, 0, 0, 255}, white = {255, 255, 255, 255}, none = {0, 0, 0, 0};
    int used = 0;
    for (int i = 0; i < n; i++) {
        if (i && stops[i] < stops[i - 1]) {
            used = 0;
            break;
        }

        if (stops[i] >= 0 && stops[i] <= 1) {
            /* If the first one is at 0, it starts with the first of all, even if that is below 0. */
            const int from = used || stops[i] > 0 ? i : 0;
            q->pos[used] = stops[from];
            q->col[used++] = colors[from];
        }
    }

    q->n = used;
    if (!used) {
        q->n = 2;
        q->col[0] = black;
        q->col[1] = white;
        q->way = PGX_V_GRAD_GREY;
    } else if (!accurate) {
        q->way = used == 1 && q->pos[0] <= 0 ? PGX_V_GRAD_ENDS : PGX_V_GRAD_QUICK;
    } else if (stops[0] == 0 && stops[n - 1] == 1) {
        q->way = PGX_V_GRAD_ACCURATE;
    } else {
        /* It counts a start and an end that are missing, but then it takes the stops as they are given. What it finds
           behind them is unknown, here it is 0. */
        q->n += (q->pos[0] > 0) + (q->pos[used - 1] < 1);
        q->way = PGX_V_GRAD_RAW;
        for (int i = 0; i < q->n; i++) {
            q->pos[i] = i < n ? stops[i] : 0;
            q->col[i] = i < n ? colors[i] : none;
        }
    }
}

/* any stops, none below the one before */
static void take_all_stops(pgx_v_grad* q, int n, const float* stops, const pgx_color_var_t* colors) {
    float low = 0;
    for (int i = 0; i < n; i++) {
        low = pgx_i_minf(1, pgx_i_maxf(low, stops[i]));
        q->pos[i] = low;
        q->col[i] = colors[i];
    }

    q->n = n;
    q->way = PGX_V_GRAD_EXACT;
}

static void set_stops(pgx_v_grad* q, int n, const float* stops, const pgx_color_var_t* colors, bool accurate,
                      bool exact) {
    if (!q) {
        pgx_v_error(PGX_VG_ERR_BAD_HANDLE);
        return;
    }

    if (n < 1 || n > PGX_VG_PAINT_MAX_GRAD_STOPS || !stops || !colors) {
        pgx_v_error(PGX_VG_ERR_INVALID_GRAD_STOPS);
        return;
    }

    if (!exact && (accurate ? stops[0] != 0 || stops[n - 1] != 1 : stops[0] <= 0 && (n == 1 || stops[n - 1] > 1)))
        table_before(q);

    if (exact)
        take_all_stops(q, n, stops, colors);
    else
        take_stops(q, n, stops, colors, accurate);

    q->size = pgx_v.grad_size ? pgx_v.grad_size : (int)PGX_VG_GRAD_QUALITY_FASTER;
    q->changed = true;
}

void pgx_vg_grad_set(PGX_VG_GRAD_HANDLE grad, int n, float* stops, pgx_color_var_t* colors) {
    set_stops(grad, n, stops, colors, pgx_v.grad_accurate, false);
}

void pgx_vg_grad_set_accurate(PGX_VG_GRAD_HANDLE grad, int n, const float* stops, const pgx_color_var_t* colors) {
    set_stops(grad, n, stops, colors, true, false);
}

void pgx_vg_grad_set_exact(PGX_VG_GRAD_HANDLE grad, int n, const float* stops, const pgx_color_var_t* colors) {
    set_stops(grad, n, stops, colors, true, true);
}
