/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* Lines, polygons, circles, rounded rectangles, arcs. HARDWARE.md chapter 7.
   Filled shapes are cut at whole pixels and never cover a pixel twice, so translucent colours and textures work. */
#if defined(__GNUC__) && !defined(__clang__)
/* whatever the project is built with; and no calls of memcpy() and memset(), which may be slow, in place of loops */
#pragma GCC optimize("O3", "no-tree-loop-distribute-patterns", "align-functions=16", "fp-contract=off")
#endif
/* Joined operations (fp-contract) round differently from the original library, and the last bits of a corner decide
   about pixels. */
#if defined(__clang__)
#pragma STDC FP_CONTRACT OFF
#endif

#include "pgx_internal.h"
#include "pgx_raw.h"

#define E0 PGX_AA_E0
#define E1 PGX_AA_E1
#define E2 PGX_AA_E2
#define E3 PGX_AA_E3

void pgx_set_raster_color(uint32_t rgba8888) {
    pgx_i.color = rgba8888;
    pgx_i_set(PGX_REG_DRAW_COLOR, rgba8888);
}

/* ------------------------------------------------------------------ simple shapes */
void pgx_raster_pixel(int x, int y) {
    pgx_i_rect(x, y, x + 1, y + 1);
}

/* Smooth edges blend into each other, and a gradient begins anew with every command. So with one of them switched on a
   shape has to consist of the same pieces as in the original library, not of fewer. */
static bool same_pieces(void) {
    return pgx_i.aa | (pgx_i.flags & PGX_DRAW_GRADIENT);
}

/* Both ends are drawn. The registers of the two corners are those of vertices 0 and 1, which accept negative values;
   STARTXY and ENDXY set them as well. */
void pgx_raster_line(int x0, int y0, int x1, int y1) {
    if ((x0 == x1 || y0 == y1) && !same_pieces() && !(pgx_i.flags & PGX_CULL_ALL)) { /* lines are not hidden */
        pgx_i_rect(pgx_i_min(x0, x1), pgx_i_min(y0, y1), pgx_i_max(x0, x1) + 1, pgx_i_max(y0, y1) + 1);
        return;
    }

    if (pgx_i.lost)
        pgx_i_restore(~PGX_LOST_GRAD);
    if (pgx_i.gradient)
        pgx_i_gradient(y0 < y1 ? x0 : x1, pgx_i_min(y0, y1));
    uint32_t* p = pgx_i_room(10);
    if (!p)
        return;

    if ((uint32_t)(x0 | y0 | x1 | y1) < 0x8000u) { /* the same in fewer words */
        pgx_i_put(&p, PGX_REG_STARTXY, pgx_i_yx(x0, y0));
        pgx_i_put(&p, PGX_REG_ENDXY, pgx_i_yx(x1, y1));
    } else {
        pgx_i_put(&p, PGX_REG_VERTEX_X(0), (uint32_t)pgx_clamp(x0, -32768, 32767) << 16);
        pgx_i_put(&p, PGX_REG_VERTEX_Y(0), (uint32_t)pgx_clamp(y0, -32768, 32767) << 16);
        pgx_i_put(&p, PGX_REG_VERTEX_X(1), (uint32_t)pgx_clamp(x1, -32768, 32767) << 16);
        pgx_i_put(&p, PGX_REG_VERTEX_Y(1), (uint32_t)pgx_clamp(y1, -32768, 32767) << 16);
    }

    pgx_i_put(&p, PGX_CMD_HOLD | PGX_REG_DRAW_CMD,
              PGX_DRAW_LINE | (pgx_i.gradient ? PGX_DRAW_GRADIENT : 0)
                  | (pgx_i.flags & (PGX_DRAW_GRADIENT | PGX_I_TILES_2X2)) | pgx_i.aa);
    pgx_i_end(p);
}

void pgx_raster_rect(int x, int y, int w, int h) {
    if (w > 0 && h > 0)
        pgx_i_rect(x, y, pgx_i_end_of(x, w), pgx_i_end_of(y, h));
}

/* The last edge of a triangle has two bits. The original sets both or none, depending on the one for edge 2. */
static uint32_t triangle_edges(void) {
    return (pgx_i.aa & ~E3) | (pgx_i.aa & E2) >> 1;
}

void pgx_raster_quad_f(float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3) {
    const float v[8] = {x0, y0, x1, y1, x2, y2, x3, y3};
    if (pgx_i.hidden) {
        float a = (x2 - x0) * (y3 - y1) - (x3 - x1) * (y2 - y0); /* > 0: clockwise on the screen */
        if ((a > 0 && pgx_i.hidden & PGX_CULL_CW) || (a < 0 && pgx_i.hidden & PGX_CULL_CCW))
            return;
    }

    pgx_i_quad(v, pgx_i.aa);
}

void pgx_raster_triangle_f(float x0, float y0, float x1, float y1, float x2, float y2) {
    const float v[6] = {x0, y0, x1, y1, x2, y2};
    pgx_i.tri[0] = x0;
    pgx_i.tri[1] = y0;
    pgx_i.tri[2] = x1;
    pgx_i.tri[3] = y1;
    pgx_i.tri[4] = x2;
    pgx_i.tri[5] = y2;
    if (pgx_i.hidden) {
        const float a = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);
        if (a == 0 || (a > 0 && pgx_i.hidden & PGX_CULL_CW) || (a < 0 && pgx_i.hidden & PGX_CULL_CCW))
            return;
    }

    pgx_i_tri(v, triangle_edges());
}

void pgx_raster_triangle_p0_f(float x0, float y0) {
    pgx_i_tri_corner(0, x0, y0, triangle_edges());
}

void pgx_raster_triangle_p1_f(float x1, float y1) {
    pgx_i_tri_corner(1, x1, y1, triangle_edges());
}

void pgx_raster_triangle_p2_f(float x2, float y2) {
    pgx_i_tri_corner(2, x2, y2, triangle_edges());
}

/* Corner i of a triangle goes into the registers of vertex 0, 1 or 2; the other two stay */
static void next_triangle(int vertex, const float* corner, uint32_t cmd) {
    uint32_t* p = pgx_i_room(6);
    if (!p)
        return;

    p = pgx_i_vertex(p, vertex, corner);
    pgx_i_put(&p, PGX_CMD_HOLD | PGX_REG_DRAW_CMD, cmd);
    pgx_i_end(p);
}

/* A strip replaces the vertices in turn, a fan only the last two. */
static void draw_corners(const float* corners, int n, int stride, bool fan) {
    if (n < 3)
        return;

    float v[6];
    for (int i = 0; i < 3; i++) {
        v[2 * i] = corners[i * stride];
        v[2 * i + 1] = corners[i * stride + 1];
    }

    const uint32_t edges = triangle_edges();
    pgx_i_tri(v, edges);
    for (int i = 3; i < n; i++) {
        const float* corner = corners + i * stride;
        const int vertex = fan ? 2 - (i & 1) : i % 3;
        v[2 * vertex] = corner[0];
        v[2 * vertex + 1] = corner[1];
        if (pgx_i.gradient)
            pgx_i_tri(v, edges);
        else
            next_triangle(vertex, corner, PGX_DRAW_TRIANGLE | edges | pgx_i.flags);
    }
}

void pgx_raster_triangle_strip_f(const float* corners, int n, int stride) {
    draw_corners(corners, n, stride, false);
}

void pgx_raster_triangle_fan_f(const float* corners, int n, int stride) {
    draw_corners(corners, n, stride, true);
}

void pgx_raster_quad_f_(float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3) {
    uint32_t* p;
    if (!PGX_I_VG || pgx_i.hidden || pgx_i.lost || pgx_i.gradient || !(p = pgx_i_room(18))) {
        pgx_raster_quad_f(x0, y0, x1, y1, x2, y2, x3, y3);
        return;
    }

    /* the vector unit takes the corners as they are */
    const uint32_t cmd = PGX_DRAW_QUAD | pgx_i.aa | pgx_i.flags;
    pgx_i_put(&p, PGX_REG_VERTEX_XF(0), pgx_i_bits(x0));
    pgx_i_put(&p, PGX_REG_VERTEX_YF(0), pgx_i_bits(y0));
    pgx_i_put(&p, PGX_REG_VERTEX_XF(1), pgx_i_bits(x1));
    pgx_i_put(&p, PGX_REG_VERTEX_YF(1), pgx_i_bits(y1));
    pgx_i_put(&p, PGX_REG_VERTEX_XF(2), pgx_i_bits(x2));
    pgx_i_put(&p, PGX_REG_VERTEX_YF(2), pgx_i_bits(y2));
    pgx_i_put(&p, PGX_REG_VERTEX_XF(3), pgx_i_bits(x3));
    pgx_i_put(&p, PGX_REG_VERTEX_YF(3), pgx_i_bits(y3));
    pgx_i_put(&p, PGX_CMD_HOLD | PGX_REG_DRAW_CMD, cmd);
    pgx_i.cl->offset += 18;
}

void pgx_raster_rect_f(float x, float y, float w, float h) {
    const float v[8] = {x, y, x + w, y, x + w, y + h, x, y + h};
    pgx_i_quad(v, pgx_i.aa);
}

/* ------------------------------------------------------------------ circles of whole pixels
   Column i (counted from the middle) of the flat part of such a circle is y = round(sqrt(r^2 - (i + 1)^2)) pixels high,
   as long as y > i; the steep part is its mirror image. Columns of equal height form a run. */
static int run_end(int r, int y) /* first column that is lower than y */
{
    const int64_t m = (int64_t)r * r - (int64_t)y * (y - 1); /* (i + 1)^2 < m */
    int end = (int)pgx_i_sqrt((float)m);
    while ((int64_t)end * end >= m)
        end--;
    while ((int64_t)(end + 1) * (end + 1) < m)
        end++;

    return pgx_i_min(end, y);
}

static int column(int r, int i) {
    const float square = (float)((int64_t)r * r - (int64_t)(i + 1) * (i + 1));
    return square > 0 ? (int)(pgx_i_sqrt(square) + 0.5f) : 0;
}

/* The original draws some of the following parts as lines, which are not subject to culling. */
static bool lines_begin(uint32_t* saved) /* returns true if rectangles are not drawn */
{
    *saved = pgx_i.flags;
    pgx_i.flags &= ~(uint32_t)PGX_CULL_ALL;
    return *saved & PGX_CULL_CCW;
}

/* With smooth edges switched on the lines are smooth as well, that is two rows of half the opacity. Then the order of
   the original counts. */
static void filled_lines(int x0, int y0, int x1, int y1, int r) {
    if (y1 > y0)
        pgx_i_rect(x0 - r, y0, x1 + r, y1);
    for (int i = 0, y;; i++) {
        y = column(r, i);
        pgx_raster_line(x0 - y, y0 - 1 - i, x1 + y - 1, y0 - 1 - i);
        pgx_raster_line(x0 - y, y1 + i, x1 + y - 1, y1 + i);
        if (y > i + 1 && column(r, i + 1) < y) {
            pgx_raster_line(x0 - i - 1, y0 - y, x1 + i, y0 - y);
            pgx_raster_line(x0 - i - 1, y1 + y - 1, x1 + i, y1 + y - 1);
        }

        if (column(r, i + 1) <= i + 1)
            break;
    }
}

/* The four quarters of the circle around the corners of the rectangle x0, y0, x1, y1, which is filled as well */
static void filled_pixels(int x0, int y0, int x1, int y1, int r) {
    if (r && same_pieces()) {
        filled_lines(x0, y0, x1, y1, r);
        return;
    }

    uint32_t cull;
    const bool hollow = lines_begin(&cull);
    const bool composed = pgx_i_compose((float)(x0 - r), (float)(y0 - r));
    if (r <= 1) { /* without the corners */
        if (r && x1 > x0)
            pgx_i_rect(x0, y0 - 1, x1, y0);
        if (!hollow)
            pgx_i_rect(x0 - r, y0, x1 + r, y1);
        if (r && x1 > x0)
            pgx_i_rect(x0, y1, x1, y1 + 1);
    }

    for (int y = r, i = 0, end; r > 1 && y > i; y--, i = end) {
        end = run_end(r, y);
        if (end <= i) {
            end = i;
            continue;
        }

        if (!i && !hollow)
            pgx_i_rect(x0 - y, y0 - end, x1 + y, y1 + end);
        else {
            pgx_i_rect(x0 - y, y0 - end, x1 + y, y0 - i);
            pgx_i_rect(x0 - y, y1 + i, x1 + y, y1 + end);
        }

        if (y > end) { /* else this row belongs to the run itself */
            pgx_i_rect(x0 - end, y0 - y, x1 + end, y0 - y + 1);
            pgx_i_rect(x0 - end, y1 + y - 1, x1 + end, y1 + y);
        }
    }

    pgx_i_composed(composed);
    pgx_i.flags = cull;
}

/* the same, only the outermost pixels */
static void outline_pixels(int x0, int y0, int x1, int y1, int r) {
    const bool pieces = same_pieces(), lines = pieces && (x1 > x0 || y1 > y0);
    const bool hidden = pgx_i.flags & PGX_CULL_CCW; /* only the straight parts are left */
    if (hidden && !pieces) {
        uint32_t cull;
        lines_begin(&cull);
        pgx_i_rect(x0, y0 - r, x1, y0 - r + 1);
        pgx_i_rect(x0, y1 + r - 1, x1, y1 + r);
        pgx_i_rect(x0 - r, y0, x0 - r + 1, y1);
        pgx_i_rect(x1 + r - 1, y0, x1 + r, y1);
        pgx_i.flags = cull;
        return;
    }

    if (lines) {
        if (x1 > x0) {
            pgx_raster_line(x0, y0 - r, x1 - 1, y0 - r);
            pgx_raster_line(x0, y1 + r - 1, x1 - 1, y1 + r - 1);
        }

        if (y1 > y0) {
            pgx_raster_line(x0 - r, y0, x0 - r, y1 - 1);
            pgx_raster_line(x1 + r - 1, y0, x1 + r - 1, y1 - 1);
        }

        if (r <= 1)
            return;
    }
    if (hidden)
        return;

    const bool composed = pgx_i_compose((float)(x0 - r), (float)(y0 - r));
    if (r <= 1) {
        const int in = 1 - r; /* r = 0: the horizontal lines contain the corners */
        pgx_i_rect(x0, y0 - r, x1, y0 - r + 1);
        pgx_i_rect(x0, y1 + r - 1, x1, y1 + r);
        pgx_i_rect(x0 - r, y0 + in, x0 - r + 1, y1 - in);
        pgx_i_rect(x1 + r - 1, y0 + in, x1 + r, y1 - in);
    }

    for (int y = r, i = 0, end; r > 1 && y > i; y--, i = end) {
        end = run_end(r, y);
        if (end <= i) {
            end = i;
            continue;
        }

        const int k = pgx_i_min(end, y - 1); /* the pixel on the diagonal belongs to the row */
        if (!i && !pieces) {
            pgx_i_rect(x0 - end, y0 - y, x1 + end, y0 - y + 1);
            pgx_i_rect(x0 - end, y1 + y - 1, x1 + end, y1 + y);
            pgx_i_rect(x0 - y, y0 - k, x0 - y + 1, y1 + k);
            pgx_i_rect(x1 + y - 1, y0 - k, x1 + y, y1 + k);
            continue;
        }

        for (int s = 0; s < 4; s++) {
            const bool left = s & 1, top = s & 2;
            const int px = left ? x0 - end : x1 + i, py = top ? y0 - y : y1 + y - 1;
            const int qx = left ? x0 - y : x1 + y - 1, qy = top ? y0 - k : y1 + i;
            if (pieces) {
                for (int j = 0; j < end - i; j++)
                    pgx_i_rect(px + j, py, px + j + 1, py + 1);
                for (int j = 0; j < k - i; j++)
                    pgx_i_rect(qx, qy + j, qx + 1, qy + j + 1);
                continue;
            }

            pgx_i_rect(px, py, px + end - i, py + 1);
            if (k > i)
                pgx_i_rect(qx, qy, qx + 1, qy + k - i);
        }
    }

    pgx_i_composed(composed);
}

/* ------------------------------------------------------------------ rounded shapes */
static void quad(float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3, uint32_t aa) {
    const float v[8] = {x0, y0, x1, y1, x2, y2, x3, y3};
    pgx_i_quad(v, aa);
}

/* The original library converts the centre and the distance of a corner from it to 16.16 one by one and adds the
   results. */
typedef struct corner_s_ {
    int32_t x, y;
} corner_t;

static int32_t fixed(float f) {
    return (int32_t)pgx_i_fx(f);
}

PGX_INLINE uint32_t* put_corner(uint32_t* p, int i, corner_t c) {
    p[0] = PGX_REG_VERTEX_X(i);
    p[1] = (uint32_t)c.x;
    p[2] = PGX_REG_VERTEX_Y(i);
    p[3] = (uint32_t)c.y;
    return p + 4;
}

/* returns the bit for the gradient, which the GPU begins at the uppermost of the n corners */
static uint32_t before_shape(const corner_t* v, int n) {
    if (pgx_i.lost)
        pgx_i_restore(~PGX_LOST_GRAD);
    if (!pgx_i.gradient)
        return 0;

    const corner_t* top = v;
    for (int i = 1; i < n; i++)
        if (v[i].y < top->y || (v[i].y == top->y && v[i].x < top->x))
            top = v + i;
    pgx_i_gradient(top->x >> 16, top->y >> 16);

    return PGX_DRAW_GRADIENT;
}

static void triangle(const corner_t* v, uint32_t aa) {
    const uint32_t gradient = before_shape(v, 3);
    uint32_t* p = pgx_i_room(14);
    if (!p)
        return;

    for (int i = 0; i < 3; i++)
        p = put_corner(p, i, v[i]);
    p[0] = PGX_CMD_HOLD | PGX_REG_DRAW_CMD;
    p[1] = PGX_DRAW_TRIANGLE | aa | gradient | pgx_i.flags;
    pgx_i_end(p + 2);
}

/* The edges of a quad whose corners are written k places further on. */
static uint32_t turned(uint32_t aa, int k) {
    const uint32_t e = aa >> 23 & 15u;
    k &= 3;

    return ((e >> k | e << (4 - k)) & 15u) << 23;
}

/* The pixels of smooth edges depend on the direction in which the corners are given (STM32H7S7), but not on the first
   corner, and the uppermost pixel of a shape on the shape before it (both). So smooth pieces have to come in the order
   and direction of the original library.

   Quad i of a strip. v: corners at the start on one side, at the end on this side, at the end and at the start on the
   other side. aa: E0 and E2 are the sides, E3 is the start, E1 the end. */
PGX_INLINE void strip(const corner_t* v, int i, uint32_t aa) {
    uint32_t* p;
    if (!i || pgx_i.gradient) {
        aa |= before_shape(v, 4);
        p = pgx_i_room(18);
        if (!p)
            return;

        p = put_corner(put_corner(p, 0, v[0]), 3, v[3]);
        i = 0;
    } else {
        p = pgx_i_room(14);
        if (!p)
            return;
    }

    if (i && aa && !PGX_I_VG) { /* one corner stays, the direction too */
        p = put_corner(put_corner(put_corner(p, (i + 1) & 3, v[1]), (i + 2) & 3, v[2]), (i + 3) & 3, v[3]);
        aa = turned(aa, i);
    } else if (i & 1) {
        p = put_corner(put_corner(p, 0, v[1]), 3, v[2]);
        aa = (aa & ~(E1 | E3)) | (aa & E1) >> 2 | (aa & E3) << 2; /* start and end have changed places */
    } else
        p = put_corner(put_corner(p, 1, v[1]), 2, v[2]);
    p[0] = PGX_CMD_HOLD | PGX_REG_DRAW_CMD;
    p[1] = PGX_DRAW_QUAD | aa | pgx_i.flags;
    pgx_i_end(p + 2);
}

static corner_t whole(int x, int y) {
    const corner_t r = {(int32_t)((uint32_t)x << 16), (int32_t)((uint32_t)y << 16)};
    return r;
}

void pgx_raster_triangle(int x0, int y0, int x1, int y1, int x2, int y2) {
    const corner_t v[3] = {whole(x0, y0), whole(x1, y1), whole(x2, y2)};
    triangle(v, triangle_edges());
}

void pgx_raster_quad(int x0, int y0, int x1, int y1, int x2, int y2, int x3, int y3) {
    const corner_t v[4] = {whole(x0, y0), whole(x1, y1), whole(x2, y2), whole(x3, y3)};
    strip(v, 0, pgx_i.aa);
}

/* > 0: the corners run clockwise on the screen. The difference of two coordinates may need 33 bits. */
static int64_t turn(int32_t ax, int32_t ay, int32_t bx, int32_t by, int32_t cx, int32_t cy, int32_t dx, int32_t dy) {
    return ((int64_t)bx - ax) * ((int64_t)dy - cy) - ((int64_t)dx - cx) * ((int64_t)by - ay);
}

static bool culled(int64_t area) {
    return (area > 0 && pgx_i.hidden & PGX_CULL_CW) || (area < 0 && pgx_i.hidden & PGX_CULL_CCW);
}

void pgx_raster_rect_fx(int x, int y, int w, int h) {
    const int32_t right = (int32_t)((uint32_t)x + (uint32_t)w), bottom = (int32_t)((uint32_t)y + (uint32_t)h);
    const corner_t v[4] = {{x, y}, {right, y}, {right, bottom}, {x, bottom}};
    strip(v, 0, pgx_i.aa);
}

void pgx_raster_triangle_fx(int x0, int y0, int x1, int y1, int x2, int y2) {
    if (pgx_i.hidden && culled(turn(x0, y0, x1, y1, x0, y0, x2, y2)))
        return;

    if (pgx_i.lost || pgx_i.gradient) {
        const corner_t v[3] = {{x0, y0}, {x1, y1}, {x2, y2}};
        triangle(v, triangle_edges());
        return;
    }

    uint32_t* p = pgx_i_room(14);
    if (!p)
        return;

    p = put_corner(p, 0, (corner_t){x0, y0});
    p = put_corner(p, 1, (corner_t){x1, y1});
    p = put_corner(p, 2, (corner_t){x2, y2});
    p[0] = PGX_CMD_HOLD | PGX_REG_DRAW_CMD;
    p[1] = PGX_DRAW_TRIANGLE | triangle_edges() | pgx_i.flags;
    pgx_i_end(p + 2);
}

void pgx_raster_quad_fx(int x0, int y0, int x1, int y1, int x2, int y2, int x3, int y3) {
    if (pgx_i.hidden && culled(turn(x0, y0, x2, y2, x1, y1, x3, y3)))
        return;

    const corner_t v[4] = {{x0, y0}, {x1, y1}, {x2, y2}, {x3, y3}};
    strip(v, 0, pgx_i.aa);
}

/* Circles are polygons whose corners lie on the circle. The numbers of corners, their positions and the order of the
   corners are those of the original library, so that every pixel is the same. */
#define SIDES (E0 | E2) /* of a strip */

/* The original begins its pieces of rings at the inner corner: its edges E0 to E3 are E3, E0, E1, E2 of the strip. */
static uint32_t state_edges(void) {
    return (pgx_i.aa & (E1 | E2 | E3)) << 1 | (pgx_i.aa & E0) >> 3;
}

typedef struct step_s_ {
    float c, s;
} step_t;

static int steps(float r) /* chords per quarter: 8, 12, 16, 20 or 24 */
{
    if (!(r < 100))
        return 24;

    const int n = (int)(r * 0.942477796f + 0.5f); /* chords of 20/3 pixels, a multiple of 16 */
    return pgx_i_max(8, (n + 15) / 16 * 4);
}

static step_t step_of(int q) /* cosine and sine of a quarter / q */
{
    static const step_t table[5] = {{0.980785251f, 0.195090324f},
                                    {0.991444886f, 0.130526185f},
                                    {0.995184720f, 0.0980171412f},
                                    {0.996917307f, 0.0784590989f},
                                    {0.997858942f, 0.0654031262f}};
    return table[q / 4 - 2];
}

PGX_INLINE uint32_t* put_x(uint32_t* p, int slot, int32_t x) {
    p[0] = PGX_REG_VERTEX_X(slot & 3);
    p[1] = (uint32_t)x;
    return p + 2;
}

PGX_INLINE uint32_t* put_y(uint32_t* p, int slot, int32_t y) {
    p[0] = PGX_REG_VERTEX_Y(slot & 3);
    p[1] = (uint32_t)y;
    return p + 2;
}

PGX_INLINE uint32_t* put_quad(uint32_t* p, uint32_t aa) {
    p[0] = PGX_CMD_HOLD | PGX_REG_DRAW_CMD;
    p[1] = PGX_DRAW_QUAD | aa | pgx_i.flags;
    return p + 2;
}

/* The strips of a filled circle, one below and one above the centre in turn. The corners move on by one place with
   every strip, so that two of the four x are already there. x: distances from the centre. */
#define STRIPS 4 /* so many at once, as pieces of lists are not much larger */

static void slices(corner_t centre, const corner_t* d, int n, uint32_t sides) {
    if (pgx_i.gradient) { /* its origin is the first corner of every piece */
        for (int i = 0; i < n; i++) {
            const int32_t x0 = d[i].x, x1 = d[i + 1].x, y0 = d[i].y, y1 = d[i + 1].y;
            const corner_t lower[4] = {{centre.x - x0, centre.y + y0},
                                       {centre.x - x1, centre.y + y1},
                                       {centre.x + x1, centre.y + y1},
                                       {centre.x + x0, centre.y + y0}};
            const corner_t upper[4] = {{centre.x - x1, centre.y - y1},
                                       {centre.x - x0, centre.y - y0},
                                       {centre.x + x0, centre.y - y0},
                                       {centre.x + x1, centre.y - y1}};
            strip(lower, 0, sides);
            strip(upper, 0, sides);
        }

        return;
    }

    if (n < 1)
        return;

    if (pgx_i.lost)
        pgx_i_restore(~PGX_LOST_GRAD);
    const int strips = pgx_i.cl && pgx_i.cl->flags & PGX_CL_CIRCULAR && pgx_i.cl->sector_size < 128 ? 1 : STRIPS;
    uint32_t* p = pgx_i_room(4 + 28 * strips);
    if (!p)
        return;

    p = put_x(put_x(p, 0, centre.x - d[0].x), 3, centre.x + d[0].x);
    for (int i = 0; i < n; i++) {
        if (i && i % strips == 0) {
            pgx_i_end(p);
            p = pgx_i_room(28 * strips);
            if (!p)
                return;
        }

        const int32_t y0 = d[i].y, y1 = d[i + 1].y;
        p = put_x(put_x(p, i + 1, centre.x - d[i + 1].x), i + 2, centre.x + d[i + 1].x);
        p = put_y(put_y(p, i, centre.y + y0), i + 1, centre.y + y1);
        p = put_y(put_y(p, i + 2, centre.y + y1), i + 3, centre.y + y0);
        p = put_quad(p, turned(sides, i));

        p = put_x(put_x(p, i + 2, centre.x - d[i].x), i, centre.x + d[i + 1].x);
        p = put_y(put_y(p, i + 1, centre.y - y1), i + 2, centre.y - y0);
        p = put_y(put_y(p, i + 3, centre.y - y0), i, centre.y - y1);
        p = put_quad(p, turned(sides, i + 1));
    }

    pgx_i_end(p);
}

/* Filled circle in horizontal strips. At the top and at the bottom, where the strips would be less than half a pixel
   high, one triangle takes the rest. */
static void disc(float x, float y, float r, bool smooth, bool fine) {
    if (!(fabsf(r) > 0))
        return;

    const int q = steps(r);
    const step_t step = step_of(q);
    float dx[24], dy[24];
    int last = 0;
    dx[0] = r;
    dy[0] = 0;
    while (last + 1 < q) {
        const float a = dx[last], b = dy[last], c = a * step.c - b * step.s, d = b * step.c + a * step.s;
        if (!fine && !(d - b >= 0.5f))
            break;

        last++;
        dx[last] = c;
        dy[last] = d;
    }

    const uint32_t sides = smooth ? SIDES : pgx_i.aa, tip = smooth ? E0 | E2 | E3 : triangle_edges();
    const corner_t c = {fixed(x), fixed(y)};
    corner_t d[24];
    for (int i = 0; i <= last; i++)
        d[i] = (corner_t){fixed(dx[i]), fixed(dy[i])};
    slices(c, d, last, sides);

    const int32_t ex = d[last].x, ey = d[last].y;
    const corner_t bottom[3] = {{c.x, fixed(y + r)}, {c.x - ex, c.y + ey}, {c.x + ex, c.y + ey}};
    const corner_t top[3] = {{c.x, fixed(y - r)}, {c.x - ex, c.y - ey}, {c.x + ex, c.y - ey}};
    triangle(bottom, tip);
    triangle(top, tip);
}

void pgx_i_disc(float x, float y, float r, bool smooth, bool fine) {
    disc(x, y, r, smooth, fine);
}

void pgx_i_plain_disc(float x, float y, float r, bool smooth) {
    disc(x, y, r, smooth, false);
}

void pgx_raster_circle(float x, float y, float r) {
    const bool composed = pgx_i_compose(x - r, y - r);
    disc(x, y, r, false, false);
    pgx_i_composed(composed);
}

void pgx_raster_circle_aa(float x, float y, float r) {
    const bool composed = pgx_i_compose(x - r, y - r);
    disc(x, y, r, true, false);
    pgx_i_composed(composed);
}

void pgx_raster_rounded_rect(int x0, int y0, int w, int h, int r) {
    if (w <= 0 || h <= 0)
        return;

    const int x1 = pgx_i_end_of(x0, w), y1 = pgx_i_end_of(y0, h);
    r = pgx_clamp(r, 0, pgx_i_min(w, h) / 2);
    if (r > 0xffff || (int64_t)x1 - x0 < 2 * r || (int64_t)y1 - y0 < 2 * r)
        return; /* almost everything lies beyond the largest coordinate */

    if (w <= 2 && !same_pieces()) {
        if (r && pgx_i.flags & PGX_CULL_CCW) { /* hides areas, but not the lines at both ends */
            uint32_t cull;
            lines_begin(&cull);
            pgx_i_rect(x0, y0, x1, y0 + 1);
            pgx_i_rect(x0, y1 - 1, x1, y1);
            pgx_i.flags = cull;
            return;
        }

        r = 0;
    }

    filled_pixels(x0 + r, y0 + r, x1 - r, y1 - r, r);
}

/* Points on the unit circle for 8, 12, 16, 20 and 24 steps per quarter. Not quite cosine and sine: the original library
   adds up steps that are a little too long. */
static const step_t quarter[80] = {/* 8 */
                                   {0.980785191f, 0.195117891f},
                                   {0.923868597f, 0.382737488f},
                                   {0.831437707f, 0.555646539f},
                                   {0.707045257f, 0.707198262f},
                                   {0.555472493f, 0.831566811f},
                                   {0.38254565f, 0.923971057f},
                                   {0.194911838f, 0.980858684f},
                                   {-0.000216439366f, 1.00004244f},
                                   /* 12 */
                                   {0.991444826f, 0.130556107f},
                                   {0.965917945f, 0.25887835f},
                                   {0.923856199f, 0.382770061f},
                                   {0.865979493f, 0.500110447f},
                                   {0.793278396f, 0.608890831f},
                                   {0.706997335f, 0.707249045f},
                                   {0.608613133f, 0.793501198f},
                                   {0.499809951f, 0.866170824f},
                                   {0.382450104f, 0.924013853f},
                                   {0.258542508f, 0.966039896f},
                                   {0.130208239f, 0.991529524f},
                                   {-0.000355944037f, 1.00004625f},
                                   /* 16 */
                                   {0.99518472f, 0.0980451703f},
                                   {0.980779767f, 0.195146114f},
                                   {0.956923902f, 0.290367156f},
                                   {0.92384696f, 0.382790715f},
                                   {0.881867588f, 0.471526206f},
                                   {0.831390321f, 0.555718541f},
                                   {0.772901416f, 0.634556413f},
                                   {0.706964493f, 0.707280099f},
                                   {0.634214818f, 0.773188829f},
                                   {0.555353463f, 0.831647396f},
                                   {0.471140295f, 0.882092535f},
                                   {0.382386714f, 0.924037993f},
                                   {0.289947927f, 0.957079649f},
                                   {0.19471471f, 0.980899036f},
                                   {0.0976046845f, 0.995266557f},
                                   {-0.000446394086f, 1.00004375f},
                                   /* 20 */
                                   {0.996917307f, 0.0784842968f},
                                   {0.987684309f, 0.156484708f},
                                   {0.972357988f, 0.233520031f},
                                   {0.951032877f, 0.309114993f},
                                   {0.923840463f, 0.382803231f},
                                   {0.890948534f, 0.454130143f},
                                   {0.852559924f, 0.522655666f},
                                   {0.808911443f, 0.587957084f},
                                   {0.760272443f, 0.649631381f},
                                   {0.706942856f, 0.707298219f},
                                   {0.649251819f, 0.760601759f},
                                   {0.587555051f, 0.809213102f},
                                   {0.522233248f, 0.852832377f},
                                   {0.453689426f, 0.891190469f},
                                   {0.382346392f, 0.924050748f},
                                   {0.308644265f, 0.95121038f},
                                   {0.23303771f, 0.972501814f},
                                   {0.155993193f, 0.987793684f},
                                   {0.0779860243f, 0.996991634f},
                                   {-0.000502571464f, 1.00003886f},
                                   /* 24 */
                                   {0.997858942f, 0.065425694f},
                                   {0.991441965f, 0.130571231f},
                                   {0.980776489f, 0.195157439f},
                                   {0.965908289f, 0.258907586f},
                                   {0.946901023f, 0.321548492f},
                                   {0.923836112f, 0.382811695f},
                                   {0.896812439f, 0.442434698f},
                                   {0.865945756f, 0.500162005f},
                                   {0.831368268f, 0.555746198f},
                                   {0.793228149f, 0.608949184f},
                                   {0.751688838f, 0.659542918f},
                                   {0.706928372f, 0.707310557f},
                                   {0.659138501f, 0.752047479f},
                                   {0.608524024f, 0.793561935f},
                                   {0.555301785f, 0.831675947f},
                                   {0.499699891f, 0.866226256f},
                                   {0.44195658f, 0.897064805f},
                                   {0.382319242f, 0.92405951f},
                                   {0.321043432f, 0.94709456f},
                                   {0.258391738f, 0.966071248f},
                                   {0.194632635f, 0.980908334f},
                                   {0.130039304f, 0.991542161f},
                                   {0.0648885444f, 0.997927129f},
                                   {-0.000540465117f, 1.00003588f}};

/* Smooth: three rectangles, and four quarters of triangles around the centres of the corners */
static void smooth_box(float x, float y, float w, float h, float r) {
    if (!(w > 0 && h > 0))
        return;

    r = pgx_i_minf(r, 0.5f * pgx_i_minf(w, h));
    if (!(r > 0) || w <= 2 || h <= 2) {
        pgx_raster_rect((int)x, (int)y, (int)w, (int)h);
        return;
    }

    const bool composed = pgx_i_compose(x, y);
    const float xa = x + r, xb = x + w - r, ya = y + r, yb = y + h - r, x1 = x + w;
    /* corner plus size, as in the original library: that rounds differently from xb and yb */
    const float right = xa + (w - 2 * r), low = ya + (h - 2 * r), bottom = yb + r;
    quad(x, ya, x1, ya, x1, low, x, low, pgx_i.aa);
    quad(xa, y, right, y, right, ya, xa, ya, pgx_i.aa);
    quad(xa, yb, right, yb, right, bottom, xa, bottom, pgx_i.aa);

    const int q = steps(r);
    const step_t* points = quarter + (q / 4 - 2) * (q + 4) / 2; /* 0, 8, 20, 36, 56 */
    /* x of the corners on the right, on the left below and on the left above; y above on the right, below, above on the
       left */
    int32_t px[3][25], py[3][25];
    px[0][0] = fixed(xb + r);
    px[1][0] = fixed(xa - r);
    px[2][0] = fixed(xa);
    py[0][0] = fixed(ya);
    py[1][0] = fixed(yb);
    py[2][0] = fixed(ya - r);
    for (int k = 0; k < q; k++) {
        const float dx = r * points[k].c, dy = r * points[k].s;
        px[0][k + 1] = fixed(xb + dx);
        px[1][k + 1] = fixed(xa - dx);
        px[2][k + 1] = fixed(xa - dy);
        py[0][k + 1] = fixed(ya - dy);
        py[1][k + 1] = fixed(yb + dy);
        py[2][k + 1] = fixed(ya - dx);
    }

    static const uint8_t corner_x[4] = {0, 0, 2, 1}, corner_y[4] = {0, 1, 2, 1};
    for (int i = 0; i < 4; i++) {
        const int32_t *to_x = px[corner_x[i]], *to_y = py[corner_y[i]];
        const corner_t centre = {fixed(i < 2 ? xb : xa), fixed(i & 1 ? yb : ya)};
        if (pgx_i.gradient) {
            for (int k = 0; k < q; k++) {
                const int odd = k & 1;
                const corner_t v[3] = {centre, {to_x[k + odd], to_y[k + odd]}, {to_x[k + !odd], to_y[k + !odd]}};
                triangle(v, E1);
            }

            continue;
        }

        if (pgx_i.lost)
            pgx_i_restore(~PGX_LOST_GRAD);
        uint32_t* p = pgx_i_room(8 + 6 * 8);
        if (!p)
            break;

        p = put_corner(put_corner(p, 0, centre), 1, (corner_t){to_x[0], to_y[0]});
        const uint32_t command = PGX_DRAW_TRIANGLE | E1 | pgx_i.flags;
        for (int k = 1; k <= q; k++) {
            if (k > 8 && k % 8 == 1) {
                pgx_i_end(p);
                p = pgx_i_room(6 * 8);
                if (!p)
                    break;
            }

            p = put_corner(p, 1 + (k & 1), (corner_t){to_x[k], to_y[k]});
            p[0] = PGX_CMD_HOLD | PGX_REG_DRAW_CMD;
            p[1] = command;
            p += 2;
        }

        if (!p)
            break;

        pgx_i_end(p);
    }

    pgx_i_composed(composed);
}

/* ------------------------------------------------------------------ rings
   Quads between the inner and the outer arc */
static void bend(float r, float w, float* in, float* out) /* the radii of the edges */
{
    w = pgx_i_maxf(w, 1);
    if (r - 0.5f * w <= 0.5f) {
        *in = 0;
        *out = w;
    } else {
        *in = r - 0.5f * w;
        *out = r + 0.5f * w;
    }
}

/* Smooth pieces: one after the other in all eighths, like in the original. The second one of a pair differs only in y.
 */
static void ring_pieces(corner_t c, const int32_t (*f)[4], int n, uint32_t aa) {
    for (int i = 0; i < 4 * n; i++) {
        const int32_t *a = f[i >> 2], *b = f[(i >> 2) + 1];
        const int32_t side = i & 1 ? -1 : 1;
        const int u = i >> 1 & 1, v = !u;
        const int32_t x[4] = {c.x + side * a[2 + u], c.x + side * a[u], c.x + side * b[u], c.x + side * b[2 + u]};
        const int32_t y[4] = {a[2 + v], a[v], b[v], b[2 + v]};
        if (pgx_i.gradient) {
            for (int m = 1; m >= -1; m -= 2) {
                const corner_t p[4] = {
                    {x[0], c.y + m * y[0]}, {x[1], c.y + m * y[1]}, {x[2], c.y + m * y[2]}, {x[3], c.y + m * y[3]}};
                strip(p, 0, aa);
            }

            continue;
        }

        if (pgx_i.lost)
            pgx_i_restore(~PGX_LOST_GRAD);
        uint32_t* p = pgx_i_room(28);
        if (!p)
            return;

        for (int k = 0; k < 4; k++)
            p = put_y(put_x(p, k, x[k]), k, c.y + y[k]);
        p = put_quad(p, aa);
        for (int k = 0; k < 4; k++)
            p = put_y(p, k, c.y - y[k]);
        pgx_i_end(put_quad(p, aa));
    }
}

/* A ring without smooth edges as strips, by eighths: n + 1 corners outside and inside, of which each eighth takes the
   places in another way. */
static void ring_strips(int32_t cx, int32_t cy, const int32_t (*f)[4], int n) {
    if (pgx_i.lost)
        pgx_i_restore(~PGX_LOST_GRAD);
    const uint32_t cmd = PGX_DRAW_QUAD | pgx_i.flags;
    const int at_once = pgx_i.cl && pgx_i.cl->flags & PGX_CL_CIRCULAR && pgx_i.cl->sector_size < 160 ? 1 : n;
    int part = 0; /* since the last strip began */
    for (int eighth = 0; eighth < 8; eighth++) {
        const int turn = eighth >> 1, mirrored = eighth & 1, step = mirrored ? -4 : 4;
        const int swapped = mirrored ^ (turn & 1);
        const int32_t across = turn == 1 || turn == 2 ? -1 : 1, down = turn >= 2 ? -1 : 1;
        const int32_t* e = f[mirrored ? n : 0];
        if (mirrored && (e[0] != e[1] || e[2] != e[3])) /* the mirror image of the corner is not quite the same */
            part = 0;

        corner_t a = {cx + across * e[swapped], cy + down * e[swapped ^ 1]},
                 b = {cx + across * e[2 + swapped], cy + down * e[2 + (swapped ^ 1)]};
        uint32_t* p = 0;
        for (int i = 0; i < n; i++) {
            e += step;
            const corner_t c = {cx + across * e[swapped], cy + down * e[swapped ^ 1]},
                           d = {cx + across * e[2 + swapped], cy + down * e[2 + (swapped ^ 1)]};
            if (pgx_i.gradient) { /* its origin is the first corner of every piece */
                strip((const corner_t[4]){a, c, d, b}, 0, 0);
                a = c;
                b = d;
                continue;
            }

            if (at_once == 1 || !i) {
                if (p)
                    pgx_i_end(p);
                p = pgx_i_room(8 + 10 * at_once);
                if (!p)
                    return;
            }

            if (!part)
                p = put_corner(put_corner(p, 0, a), 3, b);
            p = part++ & 1 ? put_corner(put_corner(p, 0, c), 3, d) : put_corner(put_corner(p, 1, c), 2, d);
            p[0] = PGX_CMD_HOLD | PGX_REG_DRAW_CMD;
            p[1] = cmd;
            p += 2;
        }

        if (p)
            pgx_i_end(p);
    }
}

static void ring(float x, float y, float r, float w, bool smooth) {
    const float half = 0.5f * pgx_i_maxf(w, 1);
    r = pgx_i_maxf(r, 1);
    const bool composed = pgx_i_compose(x - r - half, y - r - half);
    if (r - half <= 0.5f)
        disc(x, y, r + half, smooth, false);
    else {
        /* an eighth is calculated, the others are its mirror images */
        const int q = steps(r);
        const step_t step = step_of(q);
        float p[13][4];
        p[0][0] = r + half;
        p[0][1] = 0;
        p[0][2] = r - half;
        p[0][3] = 0;
        for (int i = 0; i < q / 2; i++) {
            for (int e = 0; e < 4; e += 2) {
                p[i + 1][e] = p[i][e] * step.c - p[i][e + 1] * step.s;
                p[i + 1][e + 1] = p[i][e + 1] * step.c + p[i][e] * step.s;
            }
        }

        const int32_t cx = fixed(x), cy = fixed(y);
        int32_t f[13][4];
        for (int i = 0; i <= q / 2; i++)
            for (int e = 0; e < 4; e++)
                f[i][e] = fixed(p[i][e]);

        const bool pieces = smooth || same_pieces();
        if (pieces)
            ring_pieces((corner_t){cx, cy}, (const int32_t (*)[4])f, q / 2, smooth ? E1 | E3 : pgx_i.aa);
        else
            ring_strips(cx, cy, (const int32_t (*)[4])f, q / 2);
    }

    pgx_i_composed(composed);
}

/* the last chord ends at angle b. first, last: these ends are smooth */
static void arc(float x, float y, float r, float w, float a, float b, float span, uint32_t aa, bool first, bool last) {
    float in, out;
    bend(r, w, &in, &out);
    /* in this order: the original library rounds up to one piece more if the sum is just above a whole turn */
    const float parts = span * (float)(4 * steps(r)) / 360, step = span / parts;
    const int n = pgx_i_ceil(parts);
    const int32_t cx = fixed(x), cy = fixed(y);
    float c = pgx_cos(a), s = pgx_sin(a);
    corner_t v[4] = {{0, 0}, {cx + fixed(out * c), cy + fixed(out * s)}, {cx + fixed(in * c), cy + fixed(in * s)}};
    const bool composed = pgx_i_compose(x - out, y - out);
    for (int i = 0; i < n; i++) {
        a = i == n - 1 ? b : a + step;
        c = pgx_cos(a);
        s = pgx_sin(a);
        v[0] = v[1];
        v[3] = v[2];
        v[1].x = cx + fixed(out * c);
        v[1].y = cy + fixed(out * s);
        v[2].x = cx + fixed(in * c);
        v[2].y = cy + fixed(in * s);
        strip(v, i, aa | (!i && first ? E3 : 0) | (i == n - 1 && last ? E1 : 0));
    }

    pgx_i_composed(composed);
}

static void open_arc(float x, float y, float r, float w, float a, float b, uint32_t aa, bool first, bool last) {
    const float span = fabsf(b - a);
    if (!(span > 0))
        return;

    arc(x, y, r, w, a, b, pgx_i_minf(span, 7200), aa, first, last);
}

void pgx_i_ring(float x, float y, float r, float w, bool smooth) {
    ring(x, y, r, w, smooth);
}

void pgx_i_arc(float x, float y, float r, float w, float a, float b, bool first, bool last, bool smooth) {
    open_arc(x, y, r, w, a, b, smooth ? SIDES : state_edges(), smooth && first, smooth && last);
}

void pgx_raster_stroked_circle(float x, float y, float r, float w) {
    ring(x, y, r, w, 0);
}

void pgx_raster_stroked_circle_aa(float x, float y, float r, float w) {
    ring(x, y, r, w, 1);
}

void pgx_raster_stroked_arc(float x0, float y0, float r, float w, float a, float b) {
    open_arc(x0, y0, r, w, a, b, state_edges(), 0, 0);
}

void pgx_raster_stroked_arc_aa(float x0, float y0, float r, float w, float a, float b) {
    open_arc(x0, y0, r, w, a, b, SIDES, 0, 0);
}

void pgx_raster_stroked_arc_aa_mask(float x0, float y0, float r, float w, float a, float b, uint32_t mask) {
    open_arc(x0, y0, r, w, a, b, SIDES, (mask & PGX_AA_E0) != 0, (mask & PGX_AA_E2) != 0);
}

/* One straight side; the sums are rounded like those of the original library. */
static void side(float x, float y, float w, float h, uint32_t smooth) {
    const float right = x + w, bottom = y + h;
    quad(x, y, right, y, right, bottom, x, bottom, smooth);
}

/* outline of a rounded rectangle, line wide, centred on the given edges; r: radius of the middle line */
static void frame_parts(float x, float y, float width, float height, float r, float line) {
    r = pgx_i_minf(r, pgx_i_minf(0.5f * width, 0.5f * height));
    line = pgx_i_minf(line, 2 * r);
    const float o = 0.5f * line, left = x - o, top = y - o, xa = x + r, ya = y + r;
    const float xb = width + x - r, yb = height + y - r, across = width - 2 * r, down = height - 2 * r;
    side(left, ya, line, down, E1 | E3);
    side(width + left, ya, line, down, E1 | E3);
    side(xa, top, across, line, E0 | E2);
    side(xa, height + top, across, line, E0 | E2);
    arc(xa, ya, r, line, 180, 270, 90, SIDES, 0, 0);
    arc(xb, ya, r, line, 270, 360, 90, SIDES, 0, 0);
    arc(xa, yb, r, line, 90, 180, 90, SIDES, 0, 0);
    arc(xb, yb, r, line, 0, 90, 90, SIDES, 0, 0);
}

static void frame(float x, float y, float w, float h, float r, float border) {
    if (!(w > 0 && h > 0))
        return;
    if (border < 0)
        border = 1;
    if (!(r > 0)) {
        pgx_draw_rect((int)x, (int)y, (int)w, (int)h, pgx_i.color);
        return;
    }

    if (w <= 2 || h <= 2) {
        pgx_raster_rect((int)x, (int)y, (int)w, (int)h);
        return;
    }

    const bool c = pgx_i_compose(x - 0.5f * border, y - 0.5f * border);
    frame_parts(x, y, w, h, r, pgx_i_minf(border, 0.5f * pgx_i_maxf(w, h)));
    pgx_i_composed(c);
    pgx_i.aa = E0 | E2; /* the original leaves it like this */
}

/* ------------------------------------------------------------------ shapes with a colour */
/* Like in the original library the mode for filling stays. */
static void leave_fill(const pgx_word* fill) {
    if (pgx_i.keep_state) {
        pgx_i.lost |= PGX_LOST_BLEND;
        return;
    }

    pgx_i.prog[0] = *fill;
    pgx_i.prog_n = 1;
    pgx_i.prog_ptr = CODE(0);
    pgx_i.prog_const0 = 0;
    pgx_i.rop = 1;
    pgx_i.left_blend = 0;
}

void pgx_clear(uint32_t rgba8888) {
    static const pgx_word fill = {LO_OUT, HI_END | HI_R0};
    const uint32_t color = pgx_i.color;
    int gradient = pgx_i.gradient;
    pgx_i.gradient = 0;
    pgx_i_nothing_left();
    pgx_i_restore(~(PGX_LOST_BLEND | PGX_LOST_GRAD));
    uint32_t still = pgx_i.lost & PGX_LOST_GRAD;
    pgx_i.lost = 0;
    pgx_i_set(PGX_REG_ROP, 1);
    pgx_i_code(CODE(pgx_i_program(&fill, 1)));
    pgx_set_raster_color(rgba8888);
    const pgx_i_tex* t = &pgx_i.tex[0];
    if (t->format == PGX_RGB565 && t->w > 0 && t->h > 0 && !(pgx_i.flags & PGX_DRAW_GRADIENT)
        && !((t->base | (uint32_t)t->stride | 2u * (uint32_t)pgx_i.clip[0]) & 3)
        && (t->w <= pgx_i.clip[2] ? !(t->w & 1) : !(pgx_i.clip[2] & 1))) {
        /* The GPU fills one pixel per cycle whatever its size, so two pixels are written as one of 32 bits */
        uint32_t c = (rgba8888 >> 3 & 31) << 11 | (rgba8888 >> 10 & 63) << 5 | (rgba8888 >> 19 & 31);
        pgx_i_tex d = {t->base, PGX_RGBA8888, 0, t->w / 2, t->h, t->stride};
        pgx_i_tex_regs(0, &d);
        pgx_i_set(PGX_REG_DRAW_COLOR, c << 16 | c);
        pgx_i_clip(pgx_i.clip[0] / 2, pgx_i.clip[1], pgx_i.clip[2] / 2, pgx_i.clip[3]);
        pgx_i_rect(0, 0, d.w, d.h);
        pgx_i_tex_regs(0, t);
        pgx_i_set(PGX_REG_DRAW_COLOR, rgba8888);
        pgx_i_clip(pgx_i.clip[0], pgx_i.clip[1], pgx_i.clip[2], pgx_i.clip[3]);
        const int x1 = pgx_i_min(t->w, pgx_i.clip[2]), y1 = pgx_i_min(t->h, pgx_i.clip[3]);
        pgx_i_rect(x1 - 1, y1 - 1, x1, y1); /* so that the dirty region reaches the real corner */
    } else
        pgx_i_rect(0, 0, t->w > 0 ? t->w : 0x7fff, t->h > 0 ? t->h : 0x7fff);
    pgx_i.gradient = gradient;
    pgx_i.lost = still;
    if (pgx_i.keep_state) {
        pgx_i.color = color;
        pgx_i.lost |= PGX_LOST_COLOR;
    }

    leave_fill(&fill);
}

void pgx_clear_depth(uint32_t val) {
    if (!pgx_i.cl) {
        pgx_i_error(PGX_ERR_NO_BOUND_CL);
        return;
    }

    /* Like the original library, which does this on cores without a depth unit as well */
    pgx_set_blend(PGX_BL_SRC, PGX_TEX3, PGX_NOTEX, PGX_NOTEX);
    pgx_set_raster_color(val);
    pgx_raster_rect(0, 0, pgx_i.tex[3].w, pgx_i.tex[3].h);
}

void pgx_draw_line(int x0, int y0, int x1, int y1, uint32_t c) {
    pgx_set_raster_color(c);
    pgx_raster_line(x0, y0, x1, y1);
}

void pgx_draw_line_aa(float x0, float y0, float x1, float y1, float w, uint32_t c) {
    const float dx = x1 - x0, dy = y1 - y0;
    pgx_set_raster_color(c);
    if (dx == 0 && dy == 0)
        return;

    const float half = 0.5f * pgx_i_maxf(w, 1), angle = fabsf(dx) < 0.5f ? 90 : pgx_atan(dy / dx);
    const float ox = half * pgx_sin(angle), oy = half * pgx_cos(angle);
    quad(x0 + ox, y0 - oy, x1 + ox, y1 - oy, x1 - ox, y1 + oy, x0 - ox, y0 + oy, PGX_AA_ALL);
}

void pgx_draw_circle(int x, int y, int r, uint32_t c) {
    pgx_set_raster_color(c);
    if (r <= 0 || r > 0xffff || x < -0x20000 || x > 0x20000 || y < -0x20000 || y > 0x20000)
        return; /* far outside */
    if (r <= 1) {
        pgx_i_rect(x - 1, y - 1, x + 1, y + 1);
        return;
    }

    outline_pixels(x, y, x, y, r);
}

void pgx_draw_circle_aa(float x, float y, float r, float w, uint32_t c) {
    pgx_set_raster_color(c);
    ring(x, y, r, w, 1);
}

void pgx_draw_rect(int x, int y, int w, int h, uint32_t c) {
    pgx_set_raster_color(c);
    if (w <= 0 || h <= 0)
        return;

    const int x1 = pgx_i_end_of(x, w), y1 = pgx_i_end_of(y, h);
    if (w <= 2 || h <= 2) {
        pgx_i_rect(x, y, x1, y1);
        return;
    }

    if (same_pieces()) {
        pgx_raster_line(x, y, x1 - 1, y);
        pgx_raster_line(x, y1 - 1, x1 - 1, y1 - 1);
        pgx_raster_line(x, y + 1, x, y1 - 2);
        pgx_raster_line(x1 - 1, y + 1, x1 - 1, y1 - 2);
        return;
    }

    uint32_t cull;
    lines_begin(&cull);
    const bool composed = pgx_i_compose((float)x, (float)y);
    pgx_i_rect(x, y, x1, y + 1);
    pgx_i_rect(x, y1 - 1, x1, y1);
    pgx_i_rect(x, y + 1, x + 1, y1 - 1);
    pgx_i_rect(x1 - 1, y + 1, x1, y1 - 1);
    pgx_i_composed(composed);
    pgx_i.flags = cull;
}

void pgx_draw_rounded_rect(int x0, int y0, int w, int h, int r, uint32_t c) {
    r = pgx_i_min(r, pgx_i_min(w, h) / 2);
    if (r <= 0) {
        pgx_draw_rect(x0, y0, w, h, c);
        return;
    }

    if (w <= 2 || h <= 2) {
        pgx_fill_rect(x0, y0, w, h, c);
        return;
    }

    pgx_set_raster_color(c);
    const int x1 = pgx_i_end_of(x0, w), y1 = pgx_i_end_of(y0, h);
    if (r > 0xffff || (int64_t)x1 - x0 < 2 * r || (int64_t)y1 - y0 < 2 * r)
        return; /* almost everything lies beyond the largest coordinate */

    outline_pixels(x0 + r, y0 + r, x1 - r, y1 - r, r);
}

void pgx_fill_circle(int x, int y, int r, uint32_t c) {
    pgx_set_raster_color(c);
    if (r <= 0 || r > 0xffff || x < -0x20000 || x > 0x20000 || y < -0x20000 || y > 0x20000)
        return; /* far outside */
    if (r == 1 && !same_pieces()) {
        uint32_t cull;
        lines_begin(&cull);
        pgx_i_rect(x - 1, y - 1, x + 1, y + 1);
        pgx_i.flags = cull;
    } else
        filled_pixels(x, y, x, y, r);
}

void pgx_fill_circle_aa(float x, float y, float r, uint32_t c) {
    pgx_set_raster_color(c);
    pgx_raster_circle_aa(x, y, r);
}

void pgx_fill_rounded_rect(int x0, int y0, int w, int h, int r, uint32_t c) {
    pgx_set_raster_color(c);
    pgx_raster_rounded_rect(x0, y0, w, h, r);
}

void pgx_fill_rounded_rect_aa(float x, float y, float w, float h, float r, uint32_t c) {
    pgx_set_raster_color(c);
    smooth_box(x, y, w, h, r);
}

void pgx_draw_rounded_rect_aa(float x, float y, float w, float h, float r, float border, uint32_t c) {
    pgx_set_raster_color(c);
    frame(x, y, w, h, r, border);
}

void pgx_stroke_rounded_rect_aa(float x, float y, float w, float h, float r, float border, uint32_t c) {
    const uint32_t aa = pgx_i.aa;
    pgx_draw_rounded_rect_aa(x, y, w, h, r, border, c);
    pgx_i.aa = aa;
}

void pgx_fill_triangle(int x0, int y0, int x1, int y1, int x2, int y2, uint32_t c) {
    pgx_set_raster_color(c);
    pgx_raster_triangle(x0, y0, x1, y1, x2, y2);
}

void pgx_fill_triangle_f(float x0, float y0, float x1, float y1, float x2, float y2, uint32_t c) {
    pgx_set_raster_color(c);
    pgx_raster_triangle_f(x0, y0, x1, y1, x2, y2);
}

void pgx_fill_rect(int x, int y, int w, int h, uint32_t c) {
    pgx_set_raster_color(c);
    pgx_raster_rect(x, y, w, h);
}

void pgx_fill_rect_f(float x, float y, float w, float h, uint32_t c) {
    pgx_set_raster_color(c);
    pgx_raster_rect_f(x, y, w, h);
}

void pgx_fill_quad(int x0, int y0, int x1, int y1, int x2, int y2, int x3, int y3, uint32_t c) {
    pgx_set_raster_color(c);
    pgx_raster_quad(x0, y0, x1, y1, x2, y2, x3, y3);
}

void pgx_fill_quad_f(float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3, uint32_t c) {
    pgx_set_raster_color(c);
    pgx_raster_quad_f(x0, y0, x1, y1, x2, y2, x3, y3);
}

/* The direction of the corners, > 0: clockwise on the screen. */
static bool shown(const float* a, const float* b, const float* c, bool turned) {
    if (!pgx_i.hidden)
        return true;

    float area = (b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1]);
    if (turned)
        area = -area;

    return area != 0 && !(area > 0 && pgx_i.hidden & PGX_CULL_CW) && !(area < 0 && pgx_i.hidden & PGX_CULL_CCW);
}

/* Every triangle takes over two corners from the one before, which stay in the registers. */
static void linked_triangles(const float* v, int n, int stride, bool fan) {
    if (pgx_i.lost)
        pgx_i_restore(~PGX_LOST_GRAD);
    const uint32_t cmd = PGX_DRAW_TRIANGLE | triangle_edges() | pgx_i.flags;
    uint32_t* p = pgx_i_room(8);
    if (!p)
        return;

    pgx_i_end(pgx_i_vertex(pgx_i_vertex(p, 0, v), 1, v + stride));

    const float *a = v, *b = v + stride;
    for (int i = 2, slot = 2; i < n; i++) {
        const float* c = b + stride;
        p = pgx_i_room(6);
        if (!p)
            return;

        p = pgx_i_vertex(p, slot, c);
        if (shown(a, b, c, !fan && i & 1))
            pgx_i_put(&p, PGX_CMD_HOLD | PGX_REG_DRAW_CMD, cmd);
        pgx_i_end(p);

        if (fan)
            slot = 3 - slot; /* the common corner stays in 0 */
        else {
            slot = slot == 2 ? 0 : slot + 1;
            a = b;
        }

        b = c;
    }
}

static void triangles(const float* v, int n, int stride, bool fan) {
    if (n < 3)
        return;

    if (!pgx_i.gradient) {
        linked_triangles(v, n, stride, fan);
        return;
    }

    /* here it matters which corner is the first */
    float low[2] = {1e9f, 1e9f};
    if (pgx_i.gradient)
        for (int i = 0; i < n; i++) {
            low[0] = pgx_i_minf(low[0], v[i * stride]);
            low[1] = pgx_i_minf(low[1], v[i * stride + 1]);
        }
    const bool composed = pgx_i_compose(low[0], low[1]);
    for (int i = 2; i < n; i++) {
        const float *a = fan ? v : v + (i - 2) * stride, *b = v + (i - 1) * stride, *c = v + i * stride;
        if (!fan && i & 1)
            pgx_raster_triangle_f(b[0], b[1], a[0], a[1], c[0], c[1]); /* keep the direction */
        else
            pgx_raster_triangle_f(a[0], a[1], b[0], b[1], c[0], c[1]);
    }

    pgx_i_composed(composed);
}

void pgx_fill_triangle_strip_f(float* v, int n, int stride, uint32_t c) {
    if (n < 3)
        return;

    pgx_set_raster_color(c);
    triangles(v, n, stride, false);
}

void pgx_fill_triangle_fan_f(float* v, int n, int stride, uint32_t c) {
    if (n < 3)
        return;

    pgx_set_raster_color(c);
    triangles(v, n, stride, true);
}

static float distance(const float* a, const float* b) {
    const float dx = b[0] - a[0], dy = b[1] - a[1];
    return pgx_sqrt(dx * dx + dy * dy);
}

/* An edge moved to one side: its direction and the constant of its equation. */
typedef struct edge_s_ {
    float dx, dy, e;
} edge_t;

static edge_t moved(const float* a, const float* b, float ox, float oy) {
    const float x = a[0] + ox, y = a[1] - oy;
    edge_t r;
    r.dx = b[0] + ox - x;
    r.dy = b[1] - oy - y;
    r.e = r.dy * x - r.dx * y;

    return r;
}

static corner_t crossing(const edge_t* a, const edge_t* b) {
    const float d = a->dx * b->dy - a->dy * b->dx;
    corner_t r = {0, 0};
    if (!(fabsf(d) > 1e-5f)) /* almost parallel: the origin, as in the original library */
        return r;

    r.x = fixed((a->dx * b->e - b->dx * a->e) / d);
    r.y = fixed((a->dy * b->e - b->dy * a->e) / d);

    return r;
}

static float cross(const float* a, const float* b, const float* c) /* twice the area, > 0: clockwise on the screen */
{
    return (b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1]);
}

/* The hole closes at this border width: twice the distance of the point p from the line through a and b */
static float width_to(const float* p, const float* a, const float* b) {
    const float dx = b[0] - a[0], dy = b[1] - a[1];
    return 2 * fabsf((p[0] - a[0]) * dy - (p[1] - a[1]) * dx) / distance(a, b);
}

static float hole_of_triangle(const float* v) /* the centre of the inner circle and an edge */
{
    const float l0 = distance(v, v + 2), l1 = distance(v + 2, v + 4), l2 = distance(v + 4, v), sum = l0 + l1 + l2;
    const float centre[2] = {(l1 * v[0] + l2 * v[2] + l0 * v[4]) / sum, (l1 * v[1] + l2 * v[3] + l0 * v[5]) / sum};

    return width_to(centre, v, v + 2);
}

static float hole_of_quad(const float* v) /* the least distance of a corner from the diagonal beside it */
{
    /* in this order, as a diagonal without length gives no number */
    float least = pgx_i_minf(width_to(v, v + 2, v + 6), width_to(v + 4, v + 2, v + 6));
    least = pgx_i_minf(least, width_to(v + 2, v, v + 4));

    return 0.5f * pgx_i_minf(least, width_to(v + 6, v, v + 4));
}

/* Twice the area of a quad, or 0 in convex if it turns both ways by more than 1 % of the area of all corners. */
static float area_of_quad(const float* v, bool* convex) {
    float turn[4];
    for (int i = 0; i < 4; i++)
        turn[i] = cross(v + 2 * i, v + 2 * ((i + 1) & 3), v + 2 * ((i + 2) & 3));

    const float all = turn[1] + turn[0] + turn[2] + turn[3], part = 0.01f * fabsf(all);
    bool left = false, right = false;
    for (int i = 0; i < 4; i++)
        if (!(fabsf(turn[i]) < part)) {
            left = left || turn[i] < 0;
            right = right || turn[i] > 0;
        }

    *convex = !(left && right);

    return 0.5f * all;
}

static float square_of_distance(const float* a, const float* b) {
    const float dx = b[0] - a[0], dy = b[1] - a[1];

    return dx * dx + dy * dy;
}

/* Twice the area, or 0 if it is next to nothing or a side is: the original library draws no outline then. Rounded like
   there, which decides about the side for slivers. */
static float area_of_triangle(const float* v) {
    const float least = 1e-5f, square = 1e-10f;

    const float area = (v[2] - v[0]) * (v[5] - v[3]) - (v[3] - v[1]) * (v[4] - v[2]);

    /* A number too large for the calculation is not small: then the area is none, and the outline is drawn. */
    const bool small = fabsf(area) <= least || square_of_distance(v, v + 2) <= square
                       || square_of_distance(v + 2, v + 4) <= square || square_of_distance(v + 4, v) <= square;

    return small ? 0 : area;
}

/* Outline of a polygon with 3 or 4 corners. Two triangles for every edge, of which the sides along the outline are
   smooth. Like the original it draws nothing if a quad is not convex; pgx_vg_draw_path() can do that. */
static void outline(const float* v, int n, float w, uint32_t rgba) {
    bool convex = true;
    const float area = n == 3 ? area_of_triangle(v) : area_of_quad(v, &convex);
    if (n == 3 && area == 0)
        return;

    const bool negative = n == 3 && w < 0; /* counts as 1 in the original library, also if the triangle is narrow */
    if (!(w > (n == 4 ? 0.04f : 0)) && !negative) { /* the original draws no thinner quad */
        if (n == 3)
            pgx_set_raster_color(rgba);
        return;
    }

    if (!convex)
        return;

    /* If the numbers are too large for the calculation there is no hole, and the width stays. */
    const float hole = n == 3 ? hole_of_triangle(v) : hole_of_quad(v);
    if (n == 3 && hole <= 0 && hole < w)
        return;

    pgx_set_raster_color(rgba);
    w = negative ? 1 : pgx_i_minf(hole, w);
    const float half = area > 0 ? -0.5f * w : 0.5f * w; /* the inner side first */
    edge_t edge[2][4];
    for (int i = 0; i < n; i++) {
        const float *a = v + 2 * i, *b = v + 2 * ((i + 1) % n), dx = b[0] - a[0], dy = b[1] - a[1],
                    length = pgx_sqrt(dx * dx + dy * dy);
        const float ox = half * dy / length, oy = half * dx / length;
        edge[0][i] = moved(a, b, ox, oy);
        edge[1][i] = moved(a, b, -ox, -oy);
    }

    corner_t p[2][4], low = {INT32_MAX, INT32_MAX};
    for (int i = 0; i < n; i++)
        for (int side = 0; side < 2; side++) {
            const corner_t c = crossing(&edge[side][(i + n - 1) % n], &edge[side][i]);
            p[side][i] = c;
            low.x = pgx_i_min(low.x, c.x);
            low.y = pgx_i_min(low.y, c.y);
        }

    const bool composed = pgx_i_compose((float)low.x * (1.0f / 65536), (float)low.y * (1.0f / 65536));
    if (pgx_i.gradient) {
        for (int i = 0; i < n; i++) {
            const int next = (i + 1) % n;
            const corner_t a[3] = {p[0][i], p[0][next], p[1][i]}, b[3] = {p[1][i], p[1][next], p[0][next]};
            triangle(a, E0);
            triangle(b, E0);
        }
    } else {
        /* inside and outside in turn: every triangle takes over two corners from the one before, which stay in the
           registers */
        static const uint32_t smooth[3] = {E2 | E3, E0, E1};
        before_shape(p[0], 1);
        uint32_t* q = pgx_i_room(8);
        if (q)
            pgx_i_end(put_corner(put_corner(q, 0, p[0][0]), 2, p[1][0]));
        for (int i = 2, slot = 1; q && i < 2 * n + 2; i++, slot = slot ? slot - 1 : 2) {
            q = pgx_i_room(6);
            if (!q)
                break;

            q = put_corner(q, slot, p[i & 1][i / 2 % n]);
            q[0] = PGX_CMD_HOLD | PGX_REG_DRAW_CMD;
            q[1] = PGX_DRAW_TRIANGLE | smooth[slot] | pgx_i.flags;
            pgx_i_end(q + 2);
        }
    }

    pgx_i_composed(composed);
}

void pgx_draw_triangle_aa(float x0, float y0, float x1, float y1, float x2, float y2, float border, uint32_t c) {
    const float v[6] = {x0, y0, x1, y1, x2, y2};
    outline(v, 3, border, c);
}

void pgx_draw_quad_aa(float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3, float border,
                      uint32_t c) {
    const float v[8] = {x0, y0, x1, y1, x2, y2, x3, y3};
    outline(v, 4, border, c);
}
