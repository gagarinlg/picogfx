/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* Shared by the vector graphics files of picogfx; not part of the interface. */
#ifndef PGX_VG_INTERNAL_H
#define PGX_VG_INTERNAL_H
#include "pgx_internal.h"
#include "pgx_vg.h"

#define PGX_V_GRAD_MOST 2048    /* colours in the table of a gradient */
typedef struct pgx_v_grad_s {
    int             n;
    float           pos[PGX_VG_PAINT_MAX_GRAD_STOPS];
    pgx_color_var_t col[PGX_VG_PAINT_MAX_GRAD_STOPS];
    pgx_buffer_t    bos[4];                     /* for up to 64, 256, 1024 and PGX_V_GRAD_MOST colours, as needed */
    pgx_buffer_t    bo;                         /* the one in use: size colours, then 256 colours in the order for lookups by index */
    int             size;                       /* number of colours in the table */
    bool            accurate;                   /* set by pgx_vg_grad_set_accurate() */
    bool            exact;                      /* set by pgx_vg_grad_set_exact(): any stops */
    bool            lookups;                    /* the second table is there */
    bool            changed;                    /* the colours in bo are out of date */
    uint32_t        epoch;                      /* pgx_i.epoch when they were drawn */
} pgx_v_grad;

typedef struct pgx_v_paint_s {
    uint8_t         type, wrap;
    bool            locked;
    bool            exact;                      /* conical: by the true angle */
    uint32_t        color;
    float           opacity;
    pgx_v_grad     *grad;
    float           g[4];                       /* x0, y0, x1, y1 or cx, cy, rx, ry */
    pgx_img_obj_t  *tex, *indices;              /* indices != 0: tex is the palette */
    float           tm[9];
} pgx_v_paint;

typedef struct pgx_v_shape_s {
    const uint8_t  *seg;
    size_t          ns;
    const float    *data;
    size_t          nd;
    float           sx, sy, ox, oy;             /* applied to the data first: x * sx + ox */
} pgx_v_shape;

typedef struct pgx_v_path_s {
    pgx_v_shape     s;
    float           m[9];
    float           box[4];
} pgx_v_path;

typedef struct pgx_v_context_s {
    bool            ready, own_stencil;
    pgx_buffer_t    stencil;
    int             w, h;
    const pgx_buffer_t *lut;                    /* of the gradient that was prepared last */
    pgx_buffer_t    dist;                       /* 128 x 128, distance from the centre, for radial gradients without radial unit */
    pgx_buffer_t    cover;                      /* 256 x 1, coverage for each stencil value, without vector unit */
    bool            exact_thin;
    bool            has_global;
    bool            perspective;        /* use the last row of the matrices */
    float           last[9];        /* of the last one from pgx_v_total(), for paints that are locked to the path */
    float           global[9];
    uint8_t         rule, quality, cap0, cap1, join;
    float           width, miter;
    const float    *dash;
    float dash_pair[2];                /* a pattern of a single length */
    size_t          dashes;
    float           dash_phase;
    bool            dash_reset;
    bool            masking, masking_shapes;    /* the second one: also what is drawn without stencil */
    pgx_img_obj_t  *mask;
    float           mask_x, mask_y;
    int             grad_size;
    bool            grad_accurate;
    uint32_t        blend, error;
    float          *pts;                        /* chords of the part of a path that is being stroked: x, y, 1 = inside a curve */
    int             npts, maxpts;
    pgx_vg_font_t  *font;
    float           font_size, font_scale;      /* points, 0 = not set; pixels per font unit */
    bool            lettering;          /* what is drawn are letters: their lines have their width after the matrix */
    uint32_t        tsvg_off;
    pgx_v_grad     *tsvg_grad;
} pgx_v_context;

extern PGX_THREAD_LOCAL pgx_v_context pgx_v;

uint32_t pgx_v_error(uint32_t e);                               /* note and return it */
/* Several shapes with one paint: begin (box in the coordinates of m), add as often as needed, end. m may differ from shape to
   shape. false = nothing visible or an error; then neither add nor end. */
bool     pgx_v_begin(const float *box, const float *m, float grow, const pgx_v_paint *q, uint8_t rule);
void     pgx_v_aim(const float *box, const float *m);           /* before each of several shapes with own matrices */
void     pgx_v_add_fill(const pgx_v_shape *s, const float *m);
void     pgx_v_add_stroke(const pgx_v_shape *s, const float *m, float width);
void     pgx_v_end(uint8_t rule, const pgx_v_paint *q, const float *m, float alpha);
uint32_t pgx_v_draw(const pgx_v_shape *s, const float *box, const float *m, const pgx_v_paint *q, uint8_t rule);
bool     pgx_v_bounds(const pgx_v_shape *s, float box[4]);      /* false = faulty data */
void     pgx_v_mul(const float *a, const float *b, float *r);   /* r = a * b; r may be one of them */
void     pgx_v_total(const float *m, float *r);                 /* global matrix * m; m = 0: identity */
bool     pgx_v_thin(const float *m, float width, float *alpha);
float    pgx_v_scale(const float *m);                           /* how much m enlarges, in the mean */
float    pgx_v_stroke_grow(const float *m, float width);                        /* how far a stroke reaches beyond the path */
void     pgx_v_paint_init(pgx_v_paint *q);
void     pgx_v_text(const pgx_v_paint *q, const char *str, float x, float y, const float *m);      /* one line; y is the base line */
#endif
