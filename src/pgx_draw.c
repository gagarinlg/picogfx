/* Lines, polygons, circles, rounded rectangles, arcs. HARDWARE.md chapter 7.
   Filled shapes are cut at whole pixels and never cover a pixel twice, so translucent colours and textures work. */
#include "pgx_internal.h"

#define E0 PGX_AA_E0
#define E1 PGX_AA_E1
#define E2 PGX_AA_E2
#define E3 PGX_AA_E3
#define TOLERANCE 0.08f                 /* largest distance between an arc and its chords in pixels */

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
    const int v[4] = { x0, y0, x1, y1 };
    for (int i = 0; i < 4; i++) pgx_i_cmd(i & 1 ? PGX_REG_VERTEX_Y(i / 2) : PGX_REG_VERTEX_X(i / 2), (uint32_t)pgx_clamp(v[i], -32768, 32767) << 16);
    pgx_i_draw(PGX_DRAW_LINE);
}

void pgx_raster_rect(int x, int y, int w, int h) { if (w > 0 && h > 0) pgx_i_rect(x, y, x + w, y + h); }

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

/* Rectangle x0, y0, x1, y1 with corner radius r; a circle if the sides are 2 r. It is cut at whole pixels: strips over the full
   width between the 45 degree points, strips above and below them, and four small triangles at the corners. */
typedef struct { float lo, hi, r, a, b; int step, ca, fb; } side;        /* of one direction: outer edges, radius, centres of the arcs; pixels per cut */

/* distance of the arc from the outer edge at position p along the edge */
static float inset(const side *s, float p)
{
    float d = p < s->a ? s->a - p : p > s->b ? p - s->b : 0;
    if (d <= 0) return 0;
    if (d >= s->r) return s->r;
    return pgx_i_maxf(s->r - sqrtf(s->r * s->r - d * d) - 0.06f, 0);     /* the arc runs through the middle between corners and chords */
}

/* next cut after p, at most end */
static int next_cut(const side *s, int p, int end)
{
    int n = s->step, a = s->ca, b = s->fb, q;
    if (p < a) q = pgx_i_min(p + n, a);
    else if (p < b) q = b;
    else q = p + n;
    return pgx_i_min(q, end);
}

/* The same with the curves of the vector unit: triangles between the centre and each piece of the outline, which touch but do not overlap */
static void curved_shape(float x0, float y0, float x1, float y1, float r, int smooth)
{
    float q = r * 0.44771525f, cx = 0.5f * (x0 + x1) + 0.137f, cy = 0.5f * (y0 + y1) + 0.219f;       /* centre on no edge between two pieces and pixels */
    uint32_t aa = smooth ? E0 : 0;
    if (pgx_i.lost) pgx_i_restore(~PGX_LOST_GRAD);
    pgx_i_set(PGX_REG_VERTEX_MODE, 1);
    pgx_i_set(PGX_REG_FAN_X, pgx_i_fx(cx));
    pgx_i_set(PGX_REG_FAN_Y, pgx_i_fx(cy));
    const float c[4][8] = { { x1 - r, y0, x1 - q, y0, x1, y0 + q, x1, y0 + r }, { x1, y1 - r, x1, y1 - q, x1 - q, y1, x1 - r, y1 },
                            { x0 + r, y1, x0 + q, y1, x0, y1 - q, x0, y1 - r }, { x0, y0 + r, x0, y0 + q, x0 + q, y0, x0 + r, y0 } };
    for (int i = 0; i < 4; i++) {
        const float *a = c[i], *b = c[(i + 1) & 3], e[4] = { a[6], a[7], b[0], b[1] };
        pgx_i_poly(a, 4, PGX_DRAW_FAN_CUBIC | aa);
        if (fabsf(e[0] - e[2]) + fabsf(e[1] - e[3]) > 0.001f) pgx_i_poly(e, 2, PGX_DRAW_FAN_EDGE | aa);
    }
}

/* Rounded rectangle from four quarter discs around the centres of the arcs and three rectangles. false = edges could run through
   centres of pixels, where neither neighbour would draw. */
static bool rounded_parts(float x0, float y0, float x1, float y1, float r, int smooth)
{
    const float c[4] = { x0 + r, y0 + r, x1 - r, y1 - r };
    for (int i = 0; i < 4; i++) if (fabsf(c[i] - (float)pgx_i_floor(c[i]) - 0.5f) < 0.01f) return false;
    if (pgx_i.lost) pgx_i_restore(~PGX_LOST_GRAD);
    pgx_i_set(PGX_REG_VERTEX_MODE, 1);
    for (int i = 0; i < 4; i++) {                               /* clockwise on the screen, from the top left */
        float cx = c[i == 0 || i == 3 ? 0 : 2], cy = c[i < 2 ? 1 : 3], u = i == 0 || i == 3 ? -r : r, v = i < 2 ? -r : r, k = 0.55228475f;
        const float p[8] = { cx + u, cy, cx + u, cy + k * v, cx + k * u, cy + v, cx, cy + v };
        pgx_i_cmd(PGX_REG_FAN_X, pgx_i_fx(cx));
        pgx_i_cmd(PGX_REG_FAN_Y, pgx_i_fx(cy));
        pgx_i_poly(p, 4, PGX_DRAW_FAN_CUBIC | (smooth ? E0 : 0));
    }
    if (c[2] > c[0]) {
        quad(c[0], y0, c[2], y0, c[2], c[1], c[0], c[1], smooth ? E0 : 0);
        quad(c[0], c[3], c[2], c[3], c[2], y1, c[0], y1, smooth ? E2 : 0);
    }
    if (c[3] > c[1]) quad(x0, c[1], x1, c[1], x1, c[3], x0, c[3], smooth ? E1 | E3 : 0);
    return true;
}

void pgx_i_round_shape(float x0, float y0, float x1, float y1, float r, int smooth)
{
    float w = x1 - x0, h = y1 - y0;
    if (!(w > 0 && h > 0)) return;
    r = pgx_i_maxf(0, pgx_i_minf(r, 0.5f * pgx_i_minf(w, h)));
    int step = pgx_i_max(1, (int)(0.85f * sqrtf(r)));
    const side sx = { x0, x1, r, x0 + r, x1 - r, step, pgx_i_ceil(x0 + r), pgx_i_floor(x1 - r) }, sy = { y0, y1, r, y0 + r, y1 - r, step, pgx_i_ceil(y0 + r), pgx_i_floor(y1 - r) };
    if (pgx_i_dev.vg && r >= 3 && !pgx_i.gradient) {
        if (w - 2 * r > 0.01f || h - 2 * r > 0.01f) { if (rounded_parts(x0, y0, x1, y1, r, smooth)) return; }
        /* Large circles: strips cost the CPU more, but the GPU much less than the thin triangles into which it divides the curves */
        if (r < 24) { curved_shape(x0, y0, x1, y1, r, smooth); return; }
    }
    float d = r * 0.29289322f;                                  /* 1 - 1 / sqrt(2) */
    int xl = pgx_i_ceil(x0 + d), xr = pgx_i_floor(x1 - d), yt = pgx_i_ceil(y0 + d), yb = pgx_i_floor(y1 - d);
    uint32_t aa = smooth ? E0 : 0;
    if (xl >= xr || yt >= yb) {                                 /* very small or thin: a polygon with the same area */
        float cut = r * 0.4634f, m = r > 0 ? cut : 0;           /* 4 corner triangles with (1 - pi / 4) r^2 each */
        if (m < 0.05f || (w < 1.5f && h < 1.5f)) {
            float k = m > 0 ? sqrtf((w * h - 0.8584f * r * r) / (w * h)) : 1.0f, cx = 0.5f * (x0 + x1), cy = 0.5f * (y0 + y1);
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
    float a = inset(&sx, (float)xl), b;
    for (int p = xl; p < xr; a = b) {                           /* above and below */
        int q = next_cut(&sx, p, xr);
        b = inset(&sx, (float)q);
        quad((float)p, y0 + a, (float)q, y0 + b, (float)q, (float)yt, (float)p, (float)yt, aa);
        quad((float)q, y1 - b, (float)p, y1 - a, (float)p, (float)yb, (float)q, (float)yb, aa);
        p = q;
    }
    a = inset(&sy, (float)yt);
    for (int p = yt; p < yb; a = b) {                           /* from left to right */
        int q = next_cut(&sy, p, yb);
        b = inset(&sy, (float)q);
        quad(x0 + a, (float)p, x1 - a, (float)p, x1 - b, (float)q, x0 + b, (float)q, smooth ? E1 | E3 : 0);
        p = q;
    }
    for (int i = 0; i < 4; i++) {                               /* the corners, first edge = arc */
        float cx = (float)(i & 1 ? xr : xl), cy = (float)(i & 2 ? yb : yt);
        float dy = inset(&sx, cx), dx = inset(&sy, cy), ax = i & 1 ? x1 - dx : x0 + dx, ay = i & 2 ? y1 - dy : y0 + dy;
        const float v[6] = { ax, cy, cx, ay, cx, cy };
        if (fabsf(ax - cx) > 0.002f && fabsf(ay - cy) > 0.002f) pgx_i_tri(v, aa);
    }
}

void pgx_raster_circle(float x, float y, float r)    { pgx_i_round_shape(x - r, y - r, x + r, y + r, r, 0); }
void pgx_raster_circle_aa(float x, float y, float r) { pgx_i_round_shape(x - r, y - r, x + r, y + r, r, 1); }
void pgx_raster_rounded_rect(int x0, int y0, int w, int h, int r) { pgx_i_round_shape((float)x0, (float)y0, (float)(x0 + w), (float)(y0 + h), (float)r, 0); }

/* ------------------------------------------------------------------ rings
   Quads between the inner and the outer arc. Neighbours share an edge with identical end points. */
static void arc(float x, float y, float r, float w, float from, float to, int smooth, int first, int last)
{
    float ro = r + 0.5f * w, ri = pgx_i_maxf(r - 0.5f * w, 0), span = to - from;
    if (!(ro > 0 && w > 0) || !(span > 0)) return;
    float half = 2.0f * sqrtf(TOLERANCE / ro);                  /* angle of a chord at this tolerance */
    int n = pgx_i_max(1, pgx_i_ceil(span * 0.017453293f / pgx_i_minf(half, 0.8f)));
    /* the circle runs through the middle between corner and middle of the chords */
    float k = 1.0f + 0.5f * (1.0f - pgx_cos(0.5f * span / (float)n));
    ro *= k; ri *= k;
    float c0 = pgx_cos(from), s0 = pgx_sin(from);
    const float cf = c0, sf = s0, cd = pgx_cos(span / (float)n), sd = pgx_sin(span / (float)n);
    const float ce = span >= 360.0f ? cf : pgx_cos(to), se = span >= 360.0f ? sf : pgx_sin(to);
    for (int i = 1; i <= n; i++) {
        float c1 = i == n ? ce : c0 * cd - s0 * sd, s1 = i == n ? se : s0 * cd + c0 * sd;
        uint32_t aa = (smooth ? E0 | E2 : 0) | (i == 1 && first ? E3 : 0) | (i == n && last ? E1 : 0);
        if (ri > 0.01f) quad(x + ro * c0, y + ro * s0, x + ro * c1, y + ro * s1, x + ri * c1, y + ri * s1, x + ri * c0, y + ri * s0, aa);
        else {
            const float v[6] = { x + ro * c0, y + ro * s0, x + ro * c1, y + ro * s1, x, y };
            pgx_i_tri(v, (smooth ? E0 : 0) | (i == n && last ? E1 : 0) | (i == 1 && first ? E2 : 0));
        }
        c0 = c1; s0 = s1;
    }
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
static void frame(float x0, float y0, float x1, float y1, float r, float w, int smooth)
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
    } else for (int i = 0; i < 4; i++) {                        /* square corner */
        float cx = i & 1 ? x1 : x0, cy = i & 2 ? y1 : y0, ex = i & 1 ? xb : xa, ey = i & 2 ? yb : ya, sx = i & 1 ? 1.0f : -1.0f, sy = i & 2 ? 1.0f : -1.0f;
        quad(cx + sx * o, cy + sy * o, ex, cy + sy * o, ex, cy - sy * o, cx + sx * o, cy - sy * o, smooth ? E0 | E3 : 0);
        if (r_in > o) quad(cx + sx * o, cy - sy * o, cx - sx * o, cy - sy * o, cx - sx * o, ey, cx + sx * o, ey, smooth ? E1 | E3 : 0);
    }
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
        pgx_i_set(PGX_REG_CLIPMIN, pgx_i_yx(pgx_i.clip[0] / 2, pgx_i.clip[1]));
        pgx_i_set(PGX_REG_CLIPMAX, pgx_i_yx(pgx_i.clip[2] / 2, pgx_i.clip[3]));
        pgx_i_rect(0, 0, d.w, d.h);
        pgx_i_tex_regs(0, t);
        pgx_i_set(PGX_REG_DRAW_COLOR, rgba8888);
        pgx_i_set(PGX_REG_CLIPMIN, pgx_i_yx(pgx_i.clip[0], pgx_i.clip[1]));
        pgx_i_set(PGX_REG_CLIPMAX, pgx_i_yx(pgx_i.clip[2], pgx_i.clip[3]));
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
    float dx = x1 - x0, dy = y1 - y0, l = sqrtf(dx * dx + dy * dy);
    if (!(l > 0) || !(w > 0)) return;
    float nx = -dy * 0.5f * w / l, ny = dx * 0.5f * w / l;
    pgx_set_raster_color(c);
    quad(x0 + nx, y0 + ny, x1 + nx, y1 + ny, x1 - nx, y1 - ny, x0 - nx, y0 - ny, PGX_AA_ALL);
}

void pgx_draw_circle(int x, int y, int r, uint32_t c)
{
    if (r <= 0) return;
    pgx_set_raster_color(c);
    if (r <= 1) { pgx_i_rect(x - 1, y - 1, x + 1, y + 1); return; }
    /* pixels whose centre is nearest to the circle, one per column in the flat and one per row in the steep part */
    for (int i = 0; i < r; i++) {
        float d = (float)i + 0.5f, m = (float)r - 0.5f;
        int j = pgx_i_round(sqrtf(pgx_i_maxf(m * m - d * d, 0)) - 0.5f);
        if (j < i) break;
        for (int k = 0; k < 4; k++) {
            int px = k & 1 ? x - 1 - i : x + i, py = k & 2 ? y - 1 - j : y + j;
            pgx_raster_pixel(px, py);
            if (i != j) pgx_raster_pixel(k & 1 ? x - 1 - j : x + j, k & 2 ? y - 1 - i : y + i);
        }
    }
}

void pgx_draw_circle_aa(float x, float y, float r, float w, uint32_t c) { pgx_set_raster_color(c); ring(x, y, r, w, 1); }

void pgx_draw_rect(int x, int y, int w, int h, uint32_t c)
{
    if (w <= 0 || h <= 0) return;
    pgx_set_raster_color(c);
    if (w <= 2 || h <= 2) { pgx_i_rect(x, y, x + w, y + h); return; }
    pgx_i_rect(x, y, x + w, y + 1);
    pgx_i_rect(x, y + h - 1, x + w, y + h);
    pgx_i_rect(x, y + 1, x + 1, y + h - 1);
    pgx_i_rect(x + w - 1, y + 1, x + w, y + h - 1);
}

void pgx_draw_rounded_rect(int x0, int y0, int w, int h, int r, uint32_t c)
{
    r = pgx_i_min(r, pgx_i_min(w, h) / 2);
    if (r <= 0) { pgx_draw_rect(x0, y0, w, h, c); return; }
    if (w <= 2 || h <= 2) { pgx_fill_rect(x0, y0, w, h, c); return; }
    pgx_set_raster_color(c);
    pgx_i_rect(x0 + r, y0, x0 + w - r, y0 + 1);
    pgx_i_rect(x0 + r, y0 + h - 1, x0 + w - r, y0 + h);
    pgx_i_rect(x0, y0 + r, x0 + 1, y0 + h - r);
    pgx_i_rect(x0 + w - 1, y0 + r, x0 + w, y0 + h - r);
    for (int i = 0; i < r; i++) {                               /* as in pgx_draw_circle() */
        float d = (float)i + 0.5f, m = (float)r - 0.5f;
        int j = pgx_i_round(sqrtf(pgx_i_maxf(m * m - d * d, 0)) - 0.5f);
        if (j < i) break;
        for (int k = 0; k < 4; k++) {
            int cx = k & 1 ? x0 + r : x0 + w - r, cy = k & 2 ? y0 + r : y0 + h - r;
            pgx_raster_pixel(k & 1 ? cx - 1 - i : cx + i, k & 2 ? cy - 1 - j : cy + j);
            if (i != j) pgx_raster_pixel(k & 1 ? cx - 1 - j : cx + j, k & 2 ? cy - 1 - i : cy + i);
        }
    }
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

void pgx_fill_triangle_strip_f(float *v, int n, int stride, uint32_t c)
{
    pgx_set_raster_color(c);
    for (int i = 2; i < n; i++) {
        const float *p = v + (i - 2) * stride, *q = p + stride, *r = q + stride;
        if (i & 1) pgx_raster_triangle_f(q[0], q[1], p[0], p[1], r[0], r[1]);           /* keep the direction */
        else pgx_raster_triangle_f(p[0], p[1], q[0], q[1], r[0], r[1]);
    }
}

void pgx_fill_triangle_fan_f(float *v, int n, int stride, uint32_t c)
{
    pgx_set_raster_color(c);
    for (int i = 2; i < n; i++) pgx_raster_triangle_f(v[0], v[1], v[(i - 1) * stride], v[(i - 1) * stride + 1], v[i * stride], v[i * stride + 1]);
}

/* Outline of a convex polygon, w wide, centred on the edges, corners mitred. */
static void outline(const float *v, int n, float w)
{
    float area = 0, p[4][4], h = 0.5f * w;
    if (!(w > 0)) return;
    for (int i = 0; i < n; i++) { const float *a = v + 2 * i, *b = v + 2 * ((i + 1) % n); area += a[0] * b[1] - b[0] * a[1]; }
    float sign = area > 0 ? 1.0f : -1.0f;
    for (int i = 0; i < n; i++) {
        const float *a = v + 2 * ((i + n - 1) % n), *b = v + 2 * i, *c = v + 2 * ((i + 1) % n);
        float ux = b[0] - a[0], uy = b[1] - a[1], vx = c[0] - b[0], vy = c[1] - b[1], lu = sqrtf(ux * ux + uy * uy), lv = sqrtf(vx * vx + vy * vy);
        if (!(lu > 0 && lv > 0)) return;
        /* normals to the outside; the mitre is their sum, scaled so that the distance to both edges is h */
        float mx = sign * (uy / lu + vy / lv), my = -sign * (ux / lu + vx / lv), l2 = mx * mx + my * my;
        if (l2 < 0.0001f) return;
        float k = 2.0f * h / l2;
        p[i][0] = b[0] + mx * k; p[i][1] = b[1] + my * k;
        p[i][2] = b[0] - mx * k; p[i][3] = b[1] - my * k;
    }
    for (int i = 0; i < n; i++) {
        const float *a = p[i], *b = p[(i + 1) % n];
        quad(a[0], a[1], b[0], b[1], b[2], b[3], a[2], a[3], E0 | E2);
    }
}

void pgx_draw_triangle_aa(float x0, float y0, float x1, float y1, float x2, float y2, float border, uint32_t c)
{
    const float v[6] = { x0, y0, x1, y1, x2, y2 };
    float a = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);
    float s = sqrtf((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0)) + sqrtf((x2 - x1) * (x2 - x1) + (y2 - y1) * (y2 - y1)) + sqrtf((x0 - x2) * (x0 - x2) + (y0 - y2) * (y0 - y2));
    pgx_set_raster_color(c);
    if (!(s > 0)) return;
    if (fabsf(a) / s <= 0.5f * border) {                        /* no hole left: the outer triangle */
        float k = 1.0f + 0.5f * border * s / pgx_i_maxf(fabsf(a), 0.001f), d0 = sqrtf((x2 - x1) * (x2 - x1) + (y2 - y1) * (y2 - y1)) / s, d1 = sqrtf((x0 - x2) * (x0 - x2) + (y0 - y2) * (y0 - y2)) / s, d2 = 1.0f - d0 - d1;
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
