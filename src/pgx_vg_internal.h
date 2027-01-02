/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* Shared by the vector graphics files of picogfx; not part of the interface. */
#ifndef PGX_VG_INTERNAL_H
#define PGX_VG_INTERNAL_H
#include "pgx_internal.h"
#include "pgx_vg.h"

#define PGX_V_GRAD_MOST 2048 /* colours in the table of a gradient */

/* How the table of a gradient is drawn */
typedef enum pgx_v_grad_way_e {
    PGX_V_GRAD_QUICK,
    PGX_V_GRAD_ACCURATE, /* stops from 0 to 1 */
    PGX_V_GRAD_RAW,      /* accurate, with other stops */
    PGX_V_GRAD_EXACT,    /* pgx_vg_grad_set_exact(): any stops, no holes */
    PGX_V_GRAD_GREY,     /* from black to white, for stops in the wrong order */
    PGX_V_GRAD_ENDS      /* quick, with a single stop at 0 */
} pgx_v_grad_way;

typedef struct pgx_v_grad_s {
    int n;
    float pos[PGX_VG_PAINT_MAX_GRAD_STOPS + 2]; /* PGX_V_GRAD_RAW needs two more */
    pgx_color_var_t col[PGX_VG_PAINT_MAX_GRAD_STOPS + 2];
    pgx_buffer_t bos[4]; /* for up to 64, 256, 1024 and PGX_V_GRAD_MOST colours, as needed */
    pgx_buffer_t bo;     /* the one in use: size colours, then 256 colours in the order for lookups by index */
    int size;            /* number of colours in the table */
    pgx_v_grad_way way;
    bool lookups;   /* the second table is there */
    bool changed;   /* the colours in bo are out of date */
    uint32_t epoch; /* pgx_i.epoch when they were drawn */
} pgx_v_grad;

/* which function has given the numbers of a gradient last; the paint type can be another one */
typedef enum pgx_v_numbers_e {
    PGX_V_LINE,
    PGX_V_CIRCLES,
    PGX_V_CONE
} pgx_v_numbers_t;

typedef struct pgx_v_point_s {
    float x, y;
} pgx_v_point;

typedef struct pgx_v_paint_s {
    uint8_t type, wrap;
    uint8_t numbers; /* pgx_v_numbers_t */
    bool locked;
    bool exact; /* conical: by the true angle */
    uint32_t color;
    float opacity;
    pgx_v_grad* grad;
    float g[4];                   /* x0, y0, x1, y1 or cx, cy, rx, ry */
    pgx_v_point centre;           /* of a conical one */
    pgx_img_obj_t *tex, *indices; /* indices != 0: tex is the palette */
    float tm[9];
} pgx_v_paint;

typedef struct pgx_v_shape_s {
    const uint8_t* seg;
    size_t ns;
    const float* data;
    size_t nd;
    float sx, sy, ox, oy; /* applied to the data first: x * sx + ox */
} pgx_v_shape;

typedef struct pgx_v_path_s {
    pgx_v_shape s;
    size_t count; /* of the data, as given by the program */
    float m[9];
    float box[4];
    float whole[4]; /* the same in whole pixels, for pgx_vg_path_get_bbox() */
} pgx_v_path;

typedef struct pgx_v_context_s {
    bool ready, own_stencil;
    pgx_buffer_t stencil;
    int w, h;
    int given_w, given_h; /* as they were given, w and h are multiples of 4 */
    int fit_w, fit_h;     /* the largest target for it, -1: none */
    pgx_buffer_t dist;    /* 128 x 128, distance from the centre, for radial gradients without radial unit */
    pgx_buffer_t cover;   /* 256 x 1, coverage for each stencil value, without vector unit */
    float* pts;           /* chords of the part of a path that is being stroked: x, y, 1 = inside a curve */
    int maxpts;
    pgx_v_grad* tsvg_grad;

    /* from here on pgx_vg_thread_init() clears everything */
    const pgx_buffer_t* lut; /* of the gradient that was prepared last */
    int text_w, text_h;      /* room for a text in TSVG files: the stencil of the initialisation */
    int npts;
    bool exact_thin;
    bool exact_paths;
    bool has_global;
    bool perspective;   /* use the last row of the matrices */
    bool projected;     /* a shape whose points are divided by the last row of its matrix */
    float last[9];      /* of the last one from pgx_v_total(), for paints that are locked to the path */
    uint8_t last_moves; /* Was it used for the coordinates of that shape? PGX_V_NOT_COMPARED: see last_moves() */
    bool last_kept;     /* The paint uses it anyway, until the global matrix is switched off. */
    float global[9];
    uint8_t rule, quality, cap0, cap1, join;
    float width, miter;
    const float* dash;
    float dash_pair[2]; /* a pattern of a single length */
    float dash_total;   /* when it was set; the program may have changed its memory since */
    size_t dashes;
    float dash_phase;
    bool dash_reset;
    bool radial_table;                     /* radial gradients without a unit for them */
    bool cut_large, cut_alloc, cut_buffer; /* large coordinates: enabled, without buffer, buffer bound */
    uint32_t cut_segments, cut_numbers;    /* what fits into that buffer */
    uint16_t masking;                      /* 1, or PGX_V_MASKING_ALL; no other value counts */
    pgx_img_obj_t* mask;
    float mask_x, mask_y;
    uint32_t grad_quality;
    bool grad_accurate;
    uint32_t blend, error;
    pgx_vg_font_t* font;
    float font_scale; /* pixels per font unit */
    bool lettering;   /* what is drawn are letters: their lines have their width after the matrix */
    uint32_t tsvg_off;
} pgx_v_context;

extern PGX_THREAD_LOCAL pgx_v_context pgx_v;

/* radial, but this GPU has no unit for it: drawn in the plain colour, which is an error */
static inline bool pgx_v_plain(const pgx_v_paint* q) {
    return q->type == PGX_VG_PAINT_GRAD_RADIAL && !PGX_I_RADIAL && !pgx_v.radial_table;
}

#define PGX_V_NOT_COMPARED 2u     /* only if the matrix is not that of identity */
#define PGX_V_MASKING_ALL  0x100u /* also what is drawn without stencil */

static inline bool pgx_v_masks(void) {
    return pgx_v.masking == 1 || pgx_v.masking == PGX_V_MASKING_ALL;
}

uint32_t pgx_v_error(uint32_t e); /* note and return it */

/* Several shapes with one paint: begin (box in the coordinates of m), add as often as needed, end. m may differ from
   shape to shape. false = nothing visible or an error; then neither add nor end. */
/* The original library paints fills in the box around the path, made 1.5 pixels larger along the axes of the path. With
   a matrix that makes nearly a line of everything these are less than a pixel across the line, and the quad misses
   pixels that the shape touches. */
PGX_INLINE bool pgx_v_box_misses(const float* m) {
    if (m[1] == 0 && m[3] == 0)
        return fabsf(m[0]) <= 0.001f || fabsf(m[4]) <= 0.001f;

    const float area = m[0] * m[4] - m[1] * m[3], limit = 4.4f * area * area; /* margin of 0.71 pixels */
    const float row_x2 = m[0] * m[0] + m[1] * m[1], row_y2 = m[3] * m[3] + m[4] * m[4];
    const float column_x2 = m[0] * m[0] + m[3] * m[3], column_y2 = m[1] * m[1] + m[4] * m[4];

    return limit < row_x2 * column_y2 || limit < row_y2 * column_x2 || row_x2 <= 1e-6f || row_y2 <= 1e-6f;
}

bool pgx_v_begin(const float* box, const float* m, float grow, const pgx_v_paint* q, uint8_t rule);
bool pgx_v_fills_nowhere(const float* box, const float* m, const pgx_v_paint* q);
bool pgx_v_begin_seen(const float* box, const float* m, float grow, const pgx_v_paint* q,
                      uint8_t rule);              /* that is known */
void pgx_v_aim(const float* box, const float* m); /* before each of several shapes with own matrices */
void pgx_v_add_fill(const pgx_v_shape* s, const float* m);
void pgx_v_add_stroke(const pgx_v_shape* s, const float* m, float width);
/* before pgx_v_end() with the matrix of pgx_v_add_fill(), if pgx_v_begin() had another one */
void pgx_v_frame_is_apart(void);
void pgx_v_end(uint8_t rule, const pgx_v_paint* q, const float* m, float alpha);
bool pgx_v_beside_target(const float* box, const float* m); /* a filled shape in this box would not show */
uint32_t pgx_v_draw(const pgx_v_shape* s, const float* box, const float* m, const pgx_v_paint* q, uint8_t rule);
uint32_t pgx_v_check(const pgx_v_paint* q);
uint32_t pgx_v_draw_checked(const pgx_v_shape* s, const float* box, const float* m, const pgx_v_paint* q);
bool pgx_v_refuses(const float* box, const float* m, float width);     /* too far outside, which is an error */
bool pgx_v_well_within(const float* box, const float* m, float width); /* certainly not */
bool pgx_v_bounds(const pgx_v_shape* s, float box[4]);                 /* false = faulty data */
void pgx_v_mul(const float* a, const float* b, float* r);              /* r = a * b; r may be one of them */
void pgx_v_remember(const float* m);
void pgx_v_total(const float* m, float* r); /* global matrix * m; m = 0: identity */
bool pgx_v_thin(const float* m, float width, float* alpha);
float pgx_v_scale(const float* m);                    /* how much m enlarges, in the mean */
float pgx_v_stroke_grow(const float* m, float width); /* how far a stroke reaches beyond the path */
void pgx_v_paint_init(pgx_v_paint* q);
/* one line; y is the base line */
/* pgx_vg_print() with a complete matrix */
void pgx_v_text(const pgx_v_paint* q, const char* str, float x, float y, float w, float h, uint32_t align,
                const float* m);
#endif
