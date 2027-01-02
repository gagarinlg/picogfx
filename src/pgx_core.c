/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* Start, job ring, command lists, allocator. HARDWARE.md chapter 3. */
#if defined(__GNUC__) && !defined(__clang__)
/* whatever the project is built with; and no calls of memcpy() and memset(), which may be slow, in place of loops */
#pragma GCC optimize("O3", "no-tree-loop-distribute-patterns", "align-functions=16")
#endif

#include "pgx_internal.h"
#include "pgx_raw.h"

/* State of a thread that has done nothing yet */
#define START                                                                                                          \
    {.fg = -1,                                                                                                         \
     .clip = {0, 0, 0x7fff, 0x7fff},                                                                                   \
     .prog = {{LO_OUT, HI_END | HI_R0}},                                                                               \
     .prog_n = 1,                                                                                                      \
     .prog_ptr = CODE(0),                                                                                              \
     .rop = 1}
PGX_THREAD_LOCAL pgx_i_context pgx_i = START;
pgx_i_device pgx_i_dev;
static uint32_t error_bits;

/* ------------------------------------------------------------------ copying words */
#ifdef __GNUC__
typedef uint32_t __attribute__((may_alias)) word;
#else
typedef uint32_t word;
#endif

void pgx_i_copy(void* to, const void* from, size_t bytes) {
    word* d = to;
    const word* s = from;
    size_t n = bytes / 4;

    for (; n >= 4; n -= 4, d += 4, s += 4) {
        const word a = s[0], b = s[1], c = s[2], e = s[3];
        d[0] = a;
        d[1] = b;
        d[2] = c;
        d[3] = e;
    }

    while (n--)
        *d++ = *s++;
}

void pgx_i_clear(void* to, size_t bytes) {
    word* d = to;
    size_t n = bytes / 4;

    for (; n >= 4; n -= 4, d += 4) {
        d[0] = 0;
        d[1] = 0;
        d[2] = 0;
        d[3] = 0;
    }

    while (n--)
        *d++ = 0;
}

void pgx_i_error(uint32_t e) {
    error_bits |= e;
}

uint32_t pgx_get_error(void) {
    uint32_t e = error_bits;
    error_bits = 0;
    return e;
}

void* pgx_i_alloc(size_t n) {
    void* p = pgx_host_malloc(n);
    if (p)
        pgx_i_clear(p, n);
    else
        pgx_i_error(PGX_ERR_OUT_OF_HOST_MEMORY);
    return p;
}

/* ------------------------------------------------------------------ start */
int pgx_checkGPUPresence(void) {
    return pgx_reg_read(PGX_REG_ID) == PGX_ID_PICO ? 0 : -1;
}

#define ENTRY 12 /* words of an entry in the ring */

static void ring_registers(int32_t last) {
    uint32_t base = (uint32_t)pgx_i_dev.rb->bo.base_phys;
    pgx_reg_write(PGX_REG_CLID, (uint32_t)last);
    pgx_reg_write(PGX_REG_CMDRINGSTOP, base | 6u);
    pgx_reg_write(PGX_REG_CMDADDR, base);
    pgx_reg_write(PGX_REG_CMDSIZE, 0x1000);
    pgx_reg_write(PGX_REG_CMDSTATUS, 0);
    pgx_reg_write(PGX_REG_STATUS, 0);
}

/* Everything in the next entry of the ring that is known beforehand, so that a job can start sooner */
static void prepare_entry(pgx_ringbuffer_t* rb) {
    const uint32_t base = (uint32_t)rb->bo.base_phys;
    int next = rb->offset + ENTRY;
    if ((next + ENTRY) * 4 > pgx_i_dev.slots * ENTRY * 4)
        next = 0;

    uint32_t* p = (uint32_t*)rb->bo.base_virt + rb->offset;
    p[0] = PGX_REG_CMDADDR;
    p[2] = PGX_CMD_CALL | PGX_REG_CMDSIZE;
    p[4] = PGX_REG_CLID;
    p[6] = PGX_REG_INTERRUPT;
    p[8] = PGX_CMD_HOLD | PGX_REG_CMDADDR;
    p[9] = base + 4u * (uint32_t)next;
    p[10] = PGX_CMD_HOLD | PGX_REG_CMDSIZE;
    p[11] = 0x1000;

    pgx_i_dev.next = next;
}

static int start_ring(pgx_ringbuffer_t* rb, int reset, int32_t last) {
    if (!rb || !rb->bo.base_virt || rb->bo.size < 256 || (rb->bo.base_phys & 15u)) {
        pgx_i_error(PGX_ERR_RB_INIT_FAILURE);
        return -1;
    }

    pgx_i_dev.rb = rb;
    pgx_i_dev.slots = rb->bo.size / 48;
    pgx_i_dev.seen = reset ? last : (int32_t)pgx_reg_read(PGX_REG_CLID);
    pgx_i_dev.extra = 0;
    if (reset) {
        pgx_i_clear(rb->bo.base_virt, (size_t)rb->bo.size);
        pgx_buffer_flush(&rb->bo);
        rb->offset = 0;
        rb->last_submission_id = last;
        ring_registers(last);
    }

    prepare_entry(rb);

    return 0;
}

int pgx_rb_init(pgx_ringbuffer_t* rb, int reset) {
    return start_ring(rb, reset, 0);
}

static void start_registers(void) {
    static const uint8_t one[] = {0, 4, 8};
    pgx_reg_write(PGX_REG_VERTEX_MODE, 1); /* vertices are not transformed */
    for (int i = 0; i < 9; i++)
        pgx_reg_write(PGX_REG_MATRIX(i), 0);
    for (int i = 0; i < 3; i++)
        pgx_reg_write(PGX_REG_MATRIX(one[i]), 0x3f800000u);
    pgx_reg_write(PGX_REG_CONST(0), 0);
    pgx_i_dev.bent = 0;

    static const pgx_word plain = PGX_I_PLAIN;
    pgx_reg_write(PGX_REG_IMEM_ADDR, PGX_I_PLAIN_AT);
    pgx_reg_write(PGX_REG_IMEM_LOW, plain.lo);
    pgx_reg_write(PGX_REG_IMEM_HIGH, plain.hi);
}

static void init_context(void) {
    static const pgx_i_context start = START;
    const bool compressed = pgx_i.compressed;
    pgx_i_copy(&pgx_i, &start, sizeof pgx_i);
    pgx_i.compressed = compressed;
}

int pgx_init(void) {
    pgx_i_dev.ready = false;
    pgx_i_dev.starts++;
    init_context();
    if (pgx_sys_init() != 0) {
        pgx_i_error(PGX_ERR_SYS_INIT_FAILURE);
        return -1;
    }

    if (pgx_checkGPUPresence() != 0) {
        pgx_i_error(PGX_ERR_GPU_ABSENT);
        return -1;
    }

    if (!pgx_i_dev.rb) {
        pgx_i_error(PGX_ERR_RB_INIT_FAILURE);
        return -1;
    }

    pgx_i_dev.config = pgx_reg_read(PGX_REG_CONFIG);
    pgx_i_dev.configh = pgx_reg_read(PGX_REG_CONFIGH);
#if PGX_GPU == PGX_GPU_AUTO
    pgx_i_dev.vg = (pgx_i_dev.configh & PGX_CONFIGH_VG) != 0;
    pgx_i_dev.radial = (pgx_i_dev.configh & PGX_CONFIGH_RADIAL) != 0;
    pgx_i_dev.words = pgx_i_dev.vg ? 32 : 16;
#else
    if (~pgx_detect_gpu() & PGX_GPU) { /* something is missing; what is there in addition stays unused */
        pgx_i_error(PGX_ERR_OTHER_GPU);
        return -1;
    }
#endif
    start_registers();
    pgx_i_dev.ready = true;

    return 0;
}

int pgx_reinit(void) {
    if (!pgx_i_dev.ready) {
        pgx_i_error(PGX_ERR_NO_INIT);
        return -1;
    }

    if (pgx_checkGPUPresence() != 0) {
        pgx_i_error(PGX_ERR_GPU_ABSENT);
        return -1;
    }

    if (!pgx_i_dev.rb) {
        pgx_i_error(PGX_ERR_NO_INIT);
        return -1;
    }

    /* The numbers go on, so that lists submitted before count as done. */
    if (start_ring(pgx_i_dev.rb, 1, pgx_i_dev.rb->last_submission_id))
        return -1;

    pgx_cl_unbind();
    init_context();
    error_bits = 0;
    start_registers();

    return 0;
}

const char* pgx_get_sw_device_name(void) {
    return !pgx_i_dev.ready ? "none" : PGX_I_VG ? "pico, 32 words, vector unit" : "pico, 16 words";
}

/* ------------------------------------------------------------------ job ring */
/* Job numbers have 24 bits and wrap around. A job is done if at least as many were submitted after it as are still
   waiting. */
int pgx_i_done(int32_t id) {
    if (id < 0 || !pgx_i_dev.rb)
        return 1;

    /* in this order: last is never behind */
    uint32_t now = pgx_reg_read(PGX_REG_CLID), last = (uint32_t)pgx_i_dev.rb->last_submission_id;
    return ((last - (uint32_t)id) & PGX_SUBMISSION_ID_MASK) >= ((last - now) & PGX_SUBMISSION_ID_MASK);
}

/* write a part of a buffer back from the data cache */
static void flush(const pgx_buffer_t* bo, int from, int words) {
    pgx_buffer_t b = {4 * words, bo->fd, (uint32_t*)bo->base_virt + from, bo->base_phys + 4u * (uint32_t)from};
    pgx_buffer_flush(&b);
}

#define NO_NUMBER 2

/* Entries that may not have been fetched yet, at most */
static int waiting_entries(const pgx_ringbuffer_t* rb) {
    return (int)(((uint32_t)rb->last_submission_id - (uint32_t)pgx_i_dev.seen) & PGX_SUBMISSION_ID_MASK)
           + pgx_i_dev.extra;
}

/* The ring is full as far as known: ask the GPU, and wait if it is true. */
static PGX_RARE bool make_room(const pgx_ringbuffer_t* rb, int most) {
    const int32_t last = rb->last_submission_id;
    for (int attempt = 0; attempt < 2; attempt++) {
        pgx_i_dev.seen = (int32_t)pgx_reg_read(PGX_REG_CLID);
        const bool newer = last != pgx_i_dev.extra_id;
        const int32_t after = (pgx_i_dev.extra_id + 1) & PGX_SUBMISSION_ID_MASK; /* the first job behind the others */
        if (pgx_i_dev.extra && newer && pgx_i_done(after))
            pgx_i_dev.extra = 0;
        if (waiting_entries(rb) <= most)
            return true;

        if (pgx_i_dev.extra && newer) {
            if (pgx_wait_irq_cl(after) != 0)
                break;
        } else if (pgx_i_dev.extra) {
            /* Nothing has a number that could be waited for: until the GPU has nothing to do */
            if (pgx_wait_irq_cl(last) != 0)
                break;

            for (uint32_t n = 0; pgx_reg_read(PGX_REG_STATUS) != 0; n++)
                if (n == 1u << 24)
                    return false;
            pgx_i_dev.extra = 0;
        } else
            return pgx_wait_irq_cl((last - most) & PGX_SUBMISSION_ID_MASK) == 0;
    }

    return waiting_entries(rb) <= most;
}

/* The next entry of the ring: the commands a and b, then the number of the job, then an interrupt if wanted. The
   numbers count the lists, as in the original library: with NO_NUMBER the last one is written again. The ring is locked
   by the caller. */
static int32_t put_entry(uint32_t reg_a, uint32_t a, uint32_t reg_b, uint32_t b, int irq) {
    pgx_ringbuffer_t* rb = pgx_i_dev.rb;
    /* The ring must not run into jobs that have not been fetched yet. Two slots stay free: the next one, and the one
       being executed. */
    const int most = pgx_i_dev.slots - 3;
    if (waiting_entries(rb) > most && !make_room(rb, most)) {
        pgx_i_error(PGX_ERR_DRIVER_FAILURE);
        return -1;
    }

    int32_t id = rb->last_submission_id;
    if (irq & NO_NUMBER) {
        pgx_i_dev.extra++;
        pgx_i_dev.extra_id = id;
    } else
        id = (id + 1) & PGX_SUBMISSION_ID_MASK;

    uint32_t* p = (uint32_t*)rb->bo.base_virt + rb->offset;
    if (p[0] != reg_a)
        p[0] = reg_a;
    p[1] = a;
    if (p[2] != reg_b)
        p[2] = reg_b;
    p[3] = b;
    p[5] = (uint32_t)id;
    p[7] = (uint32_t)irq & 1u;
    const uint32_t stop = p[9] | 4u;
    flush(&rb->bo, rb->offset, ENTRY);
    pgx_reg_write(PGX_REG_CMDRINGSTOP, ((uint32_t)rb->bo.base_phys + 4u * (uint32_t)rb->offset + 16u) | 4u);
    pgx_reg_write(PGX_REG_CMDRINGSTOP, stop);

    rb->offset = pgx_i_dev.next;
    rb->last_submission_id = id;
    prepare_entry(rb);

    return id;
}

static int32_t enqueue(uint32_t reg_a, uint32_t a, uint32_t reg_b, uint32_t b, int irq) {
    if (!pgx_i_dev.rb) {
        pgx_i_error(PGX_ERR_NO_INIT);
        return -1;
    }

    pgx_mutex_lock(PGX_MUTEX_RB);
    const int32_t id = put_entry(reg_a, a, reg_b, b, irq | NO_NUMBER);
    pgx_mutex_unlock(PGX_MUTEX_RB);

    return id;
}

static void keep_row(void);

/* Another list leaves a matrix with perspective behind and this one counts on 0, 0, 1 in the last row. */
static PGX_RARE void straighten(void) {
    put_entry(PGX_REG_MATRIX(6), 0, PGX_REG_MATRIX(7), 0, NO_NUMBER);
    put_entry(PGX_REG_MATRIX(8), 0x3f800000u, PGX_CMD_NOP, 0, NO_NUMBER);
    if (pgx_i.bent)
        keep_row(); /* the program may expect its matrix to stay */
}

/* plain: the list counts on 0, 0, 1 in the last row of the matrix. bent: it may leave something else there. */
static int32_t submit(uint32_t address, int words, int irq, bool plain, bool bent) {
    if (!pgx_i_dev.rb) {
        pgx_i_error(PGX_ERR_NO_INIT);
        return -1;
    }

    pgx_mutex_lock(PGX_MUTEX_RB);
    if (plain && pgx_i_dev.bent)
        straighten();

    const int32_t id = put_entry(PGX_REG_CMDADDR, address, PGX_CMD_CALL | PGX_REG_CMDSIZE, (uint32_t)words, irq);
    pgx_i_dev.bent = bent ? &pgx_i : 0;
    pgx_mutex_unlock(PGX_MUTEX_RB);

    return id;
}

/* ------------------------------------------------------------------ the ring for direct use */
void pgx_rb_reset(void) {
    if (!pgx_i_dev.rb) {
        pgx_i_error(PGX_ERR_NO_INIT);
        return;
    }

    start_ring(pgx_i_dev.rb, 1, 0);
}

void pgx_rb_inline_cmd(uint32_t reg, uint32_t value) {
    enqueue(reg, value, PGX_CMD_NOP, 0, 0);
    pgx_i_forget();
}

void pgx_rb_force_flush(void) {
    enqueue(PGX_CMD_NOP, 0, PGX_CMD_NOP, 0, 0);
}

void pgx_rb_submit_cl_id(int id) {
    if (id > 0)
        enqueue(PGX_REG_CLID, (uint32_t)id, PGX_CMD_NOP, 0, 1);
}

int pgx_rb_submit_cmdlist2(uintptr_t address, int words) {
    if (words <= 0)
        return -1;

    const int id = submit((uint32_t)address, words, 0, true, false);
    pgx_i_forget();

    return id;
}

int pgx_rb_submit_cmdlist(const pgx_cmdlist_t* cl, int words) {
    if (!cl || !cl->bo.base_virt) {
        pgx_i_error(PGX_ERR_INVALID_CL);
        return -1;
    }

    return pgx_rb_submit_cmdlist2(cl->bo.base_phys, words);
}

/* ------------------------------------------------------------------ creating command lists */
pgx_cmdlist_t pgx_cl_create_prealloc(pgx_buffer_t* bo) {
    pgx_cmdlist_t cl;
    pgx_i_clear(&cl, sizeof cl);
    cl.submission_id = cl.internal_executed_id = -1;
    if (!bo || !bo->base_virt || bo->size < 8) {
        pgx_i_error(PGX_ERR_INVALID_BO);
        return cl;
    }

    if (bo->base_phys & PGX_CL_ALIGNMENT_MASK) {
        pgx_i_error(PGX_ERR_INVALID_CL_ALIGMENT);
        return cl;
    }

    cl.bo = *bo;
    cl.size = bo->size / 8 * 2;
    cl.flags = PGX_CL_PREALLOC;

    return cl;
}

pgx_cmdlist_t pgx_cl_create_sized(int size_bytes) {
    pgx_buffer_t bo = pgx_buffer_create(size_bytes);
    if (!bo.base_virt)
        pgx_i_error(PGX_ERR_OUT_OF_GFX_MEMORY);
    pgx_cmdlist_t cl = pgx_cl_create_prealloc(&bo);
    if (bo.base_virt && !cl.bo.base_virt)
        pgx_buffer_destroy(&bo);
    cl.flags &= ~PGX_CL_PREALLOC;
    return cl;
}

pgx_cmdlist_t pgx_cl_create(void) {
    pgx_cmdlist_t cl = pgx_cl_create_sized(1024);
    cl.flags |= PGX_CL_EXPANDABLE;
    return cl;
}

static void free_pieces(pgx_cmdlist_t* cl) {
    pgx_cmdlist_t* p = cl->next;
    while (p) {
        pgx_cmdlist_t* n = p->next;
        pgx_buffer_destroy(&p->bo);
        pgx_host_free(p);
        p = n;
    }

    cl->next = 0;
}

void pgx_cl_destroy(pgx_cmdlist_t* cl) {
    if (!cl) {
        pgx_i_error(PGX_ERR_INVALID_CL);
        return;
    }

    if (pgx_i.root == cl)
        pgx_cl_unbind();
    free_pieces(cl);
    if (cl->flags & PGX_CL_PREALLOC)
        return; /* the memory belongs to the program, which can go on with the list */

    if (cl->bo.base_virt)
        pgx_buffer_destroy(&cl->bo);
    pgx_i_clear(cl, sizeof *cl);
    cl->submission_id = -1;
}

/* ------------------------------------------------------------------ circular lists
   The list is cut into sectors. The last word of a sector holds the number of its last job; the commands end 4 words
   before the end of the sector. While such a list is bound, cl->size is the end of the current sector and
   cl->internal_submitted_id the beginning of the part that has not been submitted. */
static uint32_t* sector_job(pgx_cmdlist_t* cl, int s) {
    return (uint32_t*)cl->bo.base_virt + (s + 1) * cl->sector_size - 1;
}

static void circular_submit(pgx_cmdlist_t* cl, int irq) {
    int from = cl->internal_submitted_id, n = cl->offset - from;
    if (n <= 0)
        return;

    flush(&cl->bo, from, n);
    int32_t id =
        submit((uint32_t)cl->bo.base_phys + 4u * (uint32_t)from, n, irq, !(cl->flags & PGX_CL_BENT), pgx_i.bent);
    cl->flags |= PGX_CL_BENT; /* what follows was or is written with the matrix in mind */
    if (id >= 0) {
        cl->submission_id = id;
        *sector_job(cl, (int)cl->sector_id) = (uint32_t)id;
    } else
        pgx_i_forget();
    cl->offset = (cl->offset + 3) & ~3;
    if (cl->offset > cl->size)
        cl->offset = cl->size;
    cl->internal_submitted_id = cl->offset;
}

static bool circular_next(pgx_cmdlist_t* cl) {
    circular_submit(cl, 1);
    const uint32_t next = (cl->sector_id + 1) % (uint32_t)cl->sectors;
    int32_t id = (int32_t)*sector_job(cl, (int)next);
    if (!pgx_i_done(id) && pgx_wait_irq_cl(id) != 0) {
        pgx_i_error(PGX_ERR_DRIVER_FAILURE);
        cl->flags |= PGX_CL_FULL; /* nothing more: the GPU must not see a sequence with a hole */
        cl->size = cl->offset;
        return false;
    }

    cl->sector_id = next;
    cl->offset = cl->internal_submitted_id = (int)cl->sector_id * cl->sector_size;
    cl->size = cl->offset + cl->sector_size - 4;

    return true;
}

/* ------------------------------------------------------------------ writing */
#define ROW_0_TO_1 (0x3fu << (PGX_REG_MATRIX(0) / 4 & 31)) /* MM00 to MM12 in "known" */

static inline bool knows_row(void) {
    return pgx_i.known[PGX_REG_MATRIX(6) / 128] >> (PGX_REG_MATRIX(6) / 4 & 31) & 1u;
}

/* "known" of a new list: the last row of the matrix is 0, 0, 1 */
static const uint32_t no_row[sizeof pgx_i.known / 4] = {
    [PGX_REG_MATRIX(6) / 128] = 3u << (PGX_REG_MATRIX(6) / 4 & 31),
    [PGX_REG_MATRIX(8) / 128] = 1u << (PGX_REG_MATRIX(8) / 4 & 31),
};

/* what the registers and the program memory hold, except for the last row of the matrix */
PGX_INLINE void forget_most(void) {
    if (pgx_i.lost & PGX_LOST_ROW && pgx_i.known[PGX_REG_MATRIX(0) / 128] & ROW_0_TO_1)
        pgx_i.lost &= ~PGX_LOST_ROW;
    for (size_t i = 0; i < sizeof pgx_i.known / 4; i++)
        pgx_i.known[i] = 0;
    if (pgx_i.own_words)
        pgx_i_own_gone();
    pgx_i.imem_known = 0;
    pgx_i.imem_next = 0;
    pgx_i.epoch++;
}

/* the last row of the matrix is 0, 0, 1 */
PGX_INLINE void no_perspective(void) {
    uint32_t* row = &pgx_i.shadow[PGX_REG_MATRIX(6) / 4];
    row[0] = row[1] = 0;
    row[2] = 0x3f800000u;
    pgx_i.known[PGX_REG_MATRIX(6) / 128] = no_row[PGX_REG_MATRIX(6) / 128];
    pgx_i.known[PGX_REG_MATRIX(8) / 128] = no_row[PGX_REG_MATRIX(8) / 128];
}

void pgx_i_forget(void) {
    if (pgx_i.bent && knows_row()) {
        pgx_i_copy(pgx_i.row, &pgx_i.shadow[PGX_REG_MATRIX(6) / 4], sizeof pgx_i.row);
        pgx_i.row_kept = true;
    }

    forget_most();
    if (!pgx_i.bent)
        no_perspective();
}

/* The matrix may be one of the user, who expects it to stay. Nothing is known of the other rows from here on, which
   later shows whether another matrix has been set. */
static void keep_row(void) {
    if (knows_row())
        pgx_i_copy(pgx_i.row, &pgx_i.shadow[PGX_REG_MATRIX(6) / 4], sizeof pgx_i.row);
    else if (!pgx_i.row_kept)
        return;

    pgx_i.lost |= PGX_LOST_ROW;
    pgx_i.known[PGX_REG_MATRIX(0) / 128] &= ~ROW_0_TO_1;
}

static PGX_RARE void settle_matrix(void) {
    uint32_t* p = pgx_i_room(6);
    if (!p)
        return;

    keep_row();
    pgx_i_put(&p, PGX_REG_MATRIX(6), 0);
    pgx_i_put(&p, PGX_REG_MATRIX(7), 0);
    pgx_i_put(&p, PGX_REG_MATRIX(8), 0x3f800000u);
    pgx_i_end(p);

    pgx_i.bent = false;
    pgx_i.shadow[PGX_REG_MATRIX(6) / 4] = pgx_i.shadow[PGX_REG_MATRIX(7) / 4] = 0;
    pgx_i.shadow[PGX_REG_MATRIX(8) / 4] = 0x3f800000u;
}

/* Before imem_known is cleared: what has the library written over programs of the user? */
void pgx_i_own_gone(void) {
    pgx_i.own_gone |= pgx_i.own_words & (pgx_i.imem_known | (pgx_i.no_plain ? 0 : 1u << PGX_I_PLAIN_AT));
}

/* The user chooses a program: if it is one of his own, it has to be there as he has loaded it. */
void pgx_i_own_back(uint32_t codeptr) {
    const uint32_t start = codeptr & 31u;
    if (!(pgx_i.own_words >> start & 1u))
        return;

    pgx_i_own_gone();
    const uint32_t gone = pgx_i.own_gone;
    for (uint32_t i = 0; i < (uint32_t)PGX_I_WORDS; i++) {
        if (!(gone >> i & 1u))
            continue;

        uint32_t* p = pgx_i_room(6);
        if (!p)
            return;

        pgx_i_put(&p, PGX_REG_IMEM_ADDR, i);
        pgx_i_put(&p, PGX_REG_IMEM_LOW, pgx_i.own[i].lo);
        pgx_i_put(&p, PGX_REG_IMEM_HIGH, pgx_i.own[i].hi);
        pgx_i_end(p);
    }

    pgx_i.own_gone = pgx_i.own_ptr = 0;
    pgx_i.imem_known &= ~gone;
    if (gone >> PGX_I_PLAIN_AT & 1u)
        pgx_i.no_plain = true;
}

/* The resident word is written at the end of a list. Is it part of the program that the user has chosen? */
static bool own_at_end(void) {
    const uint32_t ptr = pgx_i.shadow[PGX_REG_CODEPTR / 4];
    if (!(pgx_i.prog_const0 & PGX_RAW_CODE && pgx_i.own_words >> PGX_I_PLAIN_AT & 1u
          && pgx_i.own_words >> (ptr & 31u) & 1u))
        return false;

    pgx_i.own_ptr = ptr;

    return true;
}

static PGX_RARE void settle_plain(void) {
    static const pgx_word plain = PGX_I_PLAIN;
    uint32_t* p = pgx_i_room(6);
    if (!p)
        return;

    pgx_i_put(&p, PGX_REG_IMEM_ADDR, PGX_I_PLAIN_AT);
    pgx_i_put(&p, PGX_REG_IMEM_LOW, plain.lo);
    pgx_i_put(&p, PGX_REG_IMEM_HIGH, plain.hi);
    pgx_i_end(p);

    pgx_i.no_plain = false;
    pgx_i.imem_known &= ~(1u << PGX_I_PLAIN_AT);
    if (!(pgx_i.prog_const0 & PGX_RAW_CODE) || own_at_end())
        pgx_i.lost |= PGX_LOST_BLEND; /* the program that used the word may still be the active one */
}

void pgx_i_settle(void) {
    if (pgx_i.bent)
        settle_matrix();
    if (pgx_i.no_plain)
        settle_plain();
}

/* A grown list consists of pieces that end with a jump to the next one. The jump needs the length of its target, which
   is known later. */
#define TAIL PGX_CL_TAIL

/* Another piece, with room for so many words at once. */
static bool expand(int words) {
    const int needed = words + TAIL + 2;
    pgx_cmdlist_t *cl = pgx_i.cl, *n = cl->next;
    if (!n || n->size < needed) { /* a piece from before that is too small follows the new one */
        n = (pgx_cmdlist_t*)pgx_i_alloc(sizeof *n);
        if (!n)
            return false;

        const int size = pgx_i_min(cl->bo.size * 2, 16384);
        *n = pgx_cl_create_sized(size > 4 * needed ? size : 4 * needed);
        if (!n->bo.base_virt) {
            pgx_host_free(n);
            return false;
        }

        n->flags = PGX_CL_EXPANDABLE | PGX_CL_OWNED;
        n->root = pgx_i.root;
        n->next = cl->next;
        cl->next = n;
    }

    uint32_t* p = (uint32_t*)cl->bo.base_virt + cl->offset;
    p[0] = PGX_REG_CMDADDR;
    p[1] = (uint32_t)n->bo.base_phys;
    p[2] = PGX_REG_CMDSIZE;
    p[3] = 0; /* set by pgx_i_close() */
    cl->offset += TAIL;
    /* The piece must not stay empty: some callers find that they have nothing to write. */
    p = n->bo.base_virt;
    p[0] = PGX_CMD_NOP;
    p[1] = 0;
    n->offset = 2;
    pgx_i.cl = n;

    return true;
}

PGX_FAST uint32_t* pgx_i_more(int words) {
    pgx_cmdlist_t* cl = pgx_i.cl;
    if (!cl) {
        pgx_i_error(PGX_ERR_NO_BOUND_CL);
        return 0;
    }

    if (cl->flags & PGX_CL_FULL) { /* reported with every further command, as in the original library */
        pgx_i_error(cl->flags & PGX_CL_EXPANDABLE ? PGX_ERR_CL_EXPANSION : PGX_ERR_NON_EXPANDABLE_CL_FULL);
        return 0;
    }

    int tail = cl->flags & PGX_CL_EXPANDABLE ? TAIL : 0;
    if (cl->offset + words + tail > cl->size) {
        if (cl->flags & PGX_CL_CIRCULAR) {
            if (words > cl->sector_size - 4) {
                pgx_i_error(PGX_ERR_NON_EXPANDABLE_CL_FULL);
                cl->flags |= PGX_CL_FULL;
                cl->size = cl->offset;
                return 0;
            }

            if (!circular_next(cl))
                return 0;
        } else if (tail && expand(words)) {
            cl = pgx_i.cl;
        } else {
            pgx_i_error(tail ? PGX_ERR_CL_EXPANSION : PGX_ERR_NON_EXPANDABLE_CL_FULL);
            cl->flags |= PGX_CL_FULL; /* nothing more: the GPU must not see a sequence with a hole */
            cl->size = cl->offset;
            return 0;
        }
    }

    return (uint32_t*)cl->bo.base_virt + cl->offset;
}

uint32_t* pgx_i_more_state(int words) {
    return pgx_i.cl ? pgx_i_more(words) : 0;
}

PGX_FAST void pgx_i_cmd(uint32_t reg, uint32_t value) {
    uint32_t* p = pgx_i_room(2);
    if (!p)
        return;

    p[0] = reg;
    p[1] = value;
    pgx_i.cl->offset += 2;
}

PGX_RARE void pgx_i_without_list(uint32_t reg, uint32_t value) {
    if (!pgx_i.cl && pgx_i_dev.rb)
        enqueue(reg, value, PGX_CMD_NOP, 0, 0);
}

PGX_FAST void pgx_i_set_any(uint32_t reg, uint32_t value) {
    uint32_t* p;
    if (pgx_i_filtered(reg)) {
        if (pgx_i.known[reg / 128] >> (reg / 4 & 31) & 1u && pgx_i.shadow[reg / 4] == value)
            return;

        p = pgx_i_room_state(2); /* a new list may begin here, after which nothing is known */
        if (p)
            pgx_i_note(reg, value);
    } else
        p = pgx_i_room_state(2);

    if (!p) {
        pgx_i_without_list(reg, value);
        return;
    }

    p[0] = reg;
    p[1] = value;
    pgx_i.cl->offset += 2;
}

static bool of_matrix(uint32_t reg) {
    return reg == PGX_REG_MATMULT || (reg >= PGX_REG_MATRIX(0) && reg <= PGX_REG_MATRIX(8));
}

/* Commands from outside: remember what they change. */
static PGX_RARE void observe(uint32_t reg, uint32_t value) {
    uint32_t r = reg & 0xffffffu;
    if (r >= 0x10000u || r == PGX_REG_CMDADDR || r == PGX_REG_CMDSIZE) {
        if (r != PGX_CL_NOP)
            pgx_i_forget();
        return;
    }

    if (r >= PGX_REG_IMEM_ADDR && r <= PGX_REG_IMEM_HIGH) {
        pgx_i_own_gone();
        const uint32_t at = pgx_i.own_at & 31u;
        if (r == PGX_REG_IMEM_ADDR) {
            pgx_i.own_at = value;
        } else if (r == PGX_REG_IMEM_LOW) {
            pgx_i.own[at].lo = value;
        } else {
            pgx_i.own[at].hi = value;
            pgx_i.own_words |= 1u << at;
            pgx_i.own_gone &= ~(1u << at);
            pgx_i.own_at++;
        }

        pgx_i.imem_known = 0;
        pgx_i.imem_next = 0;
        pgx_i.no_plain = true;
        return;
    }

    if (r >= PGX_REG_MATRIX(6) && r <= PGX_REG_MATRIX(8))
        pgx_i.bent = true;
    if (of_matrix(r))
        pgx_i.matrix_off = true; /* the next blend mode with a texture switches it on */
    if (r == PGX_REG_ROP)
        pgx_i.rop = value;
    if (r == PGX_REG_CODEPTR) { /* a program of the user is active; the library must not load its own again */
        pgx_i_own_back(value);
        pgx_i.prog_const0 |= PGX_RAW_CODE;
    }

    if (r < PGX_SHADOW && pgx_i_filtered(r))
        pgx_i_note(r, value);
}

/* What is still to be restored would undo a command from outside later. */
static PGX_RARE void restore_before(uint32_t reg) {
    reg &= 0xffffffu;
    if (reg >= PGX_REG_GRAD_DX(0) && reg <= PGX_REG_GRAD_START(3) && !pgx_i.gradient)
        pgx_i_gradient_regs();

    if (pgx_i.left_blend)
        pgx_i_restore(PGX_LOST_BLEND);
    if (reg == PGX_REG_CODEPTR && pgx_i.lost & PGX_LOST_BLEND) { /* instead of the blend mode comes another program */
        pgx_i_set(PGX_REG_ROP, pgx_i.rop);
        pgx_i.lost &= ~PGX_LOST_BLEND;
    }

    /* The blend mode can wait until something is drawn or loaded. Before that the user may choose a program that is in
       the memory already, and that the one of the blend mode would overwrite. */
    const bool needs_blend = reg == PGX_REG_DRAW_CMD || (reg >= PGX_REG_IMEM_ADDR && reg <= PGX_REG_IMEM_HIGH)
                             || reg == PGX_REG_CODEPTR2 || reg == PGX_REG_CMDADDR || reg == PGX_REG_CMDSIZE
                             || reg >= PGX_SHADOW;
    pgx_i_restore(~(PGX_LOST_GRAD | (needs_blend ? 0 : PGX_LOST_BLEND)));
}

/* A raw command replaces what vector graphics have left in a register, so the next blend mode must not undo it. */
static PGX_RARE void left_no_more(uint32_t reg) {
    reg &= 0xffffffu;
    if (reg < PGX_REG_TEX_BASE(4))
        pgx_i.left &= ~PGX_LOST_TEX(reg / 16);
    else if (reg == PGX_REG_TEX_COLOR || reg == PGX_REG_DRAW_COLOR)
        pgx_i.left &= ~PGX_LOST_COLOR;
    else if (reg == PGX_REG_DST_KEY || reg == PGX_REG_ROP_COLOR || (reg >= PGX_REG_CONST(0) && reg <= PGX_REG_CONST(3)))
        pgx_i.left &= ~PGX_LOST_CONST;
}

/* Most registers only have to be remembered: those of pgx_i_filtered() without matrix, programs and ROP. Drawing and
   corners not even that. false: observe() has to look at it. */
PGX_INLINE bool noted(uint32_t r, uint32_t value) {
    static const uint32_t simple[(PGX_SHADOW + 127) / 128] = {0x0000ffffu, 0, 0x00000830u, 0xffe00000u, 0x0000000fu};
    if (r < PGX_SHADOW && simple[r / 128] >> (r / 4 & 31) & 1u) {
        pgx_i.shadow[r / 4] = value;
        pgx_i.known[r / 128] |= 1u << (r / 4 & 31);
        return true;
    }

    return r - 0x100u < 0x60u && r - 0x110u >= 0x10u;
}

void pgx_cl_add_cmd(uint32_t reg, uint32_t data) {
    const uint32_t r = reg & 0xffffffu;
    if (!pgx_i.cl) { /* no error, as in the original library */
        pgx_i_without_list(reg, data);
        observe(reg, data);
        return;
    }

    if (pgx_i.lost)
        restore_before(reg);
    if (pgx_i.left)
        left_no_more(reg);

    if (!noted(r, data)) {
        if (of_matrix(r) && pgx_i_translated())
            pgx_i_whole_matrix();
        observe(reg, data);
    }

    uint32_t* p = pgx_i_room_state(2);
    if (!p)
        return;

    p[0] = reg;
    p[1] = data;
    pgx_i.cl->offset += 2;
}

/* More commands than any list can hold must not overflow. */
static int words_of(int cmd_no) {
    return 2 * pgx_i_min(cmd_no, 1 << 28);
}

/* Too much for a list that cannot grow. Here the caller learns that, so the list stays as it is for shorter ones. */
static bool too_many(int cmd_no) {
    const pgx_cmdlist_t* cl = pgx_i.cl;
    if (!cl || cl->flags & (PGX_CL_EXPANDABLE | PGX_CL_CIRCULAR) || words_of(cmd_no) <= cl->size - cl->offset)
        return false;

    pgx_i_error(PGX_ERR_NON_EXPANDABLE_CL_FULL);

    return true;
}

/* before raw commands: what the library has to give back first */
static PGX_RARE void prepare(int cmd_no, const uint32_t* cmd) {
    for (int i = 0; pgx_i.lost && i < cmd_no; i++)
        restore_before(cmd[2 * i]);
    for (int i = 0; pgx_i.left && i < cmd_no; i++)
        left_no_more(cmd[2 * i]);
    for (int i = 0; pgx_i_translated() && i < cmd_no; i++)
        if (of_matrix(cmd[2 * i] & 0xffffffu))
            pgx_i_whole_matrix();

    for (int i = 0; pgx_i.own_words && i < cmd_no; i++)
        if ((cmd[2 * i] & 0xffffffu) == PGX_REG_CODEPTR)
            pgx_i_own_back(cmd[2 * i + 1]);
}

/* Programs of the user may have to be loaded again, and the matrix be completed. */
PGX_INLINE bool needs_more(uint32_t r) {
    return (r == PGX_REG_CODEPTR && pgx_i.own_words) || (of_matrix(r) && pgx_i_translated());
}

/* Into the list at p, and remember what they change. careful: stops before a command that prepare() has something to do
   for. Returns how many commands are left. */
PGX_INLINE int copy_noted(uint32_t* p, int cmd_no, const uint32_t* cmd, bool careful) {
    pgx_i.cl->offset += 2 * cmd_no;
    const uint32_t* const end = cmd + 2 * cmd_no;
    do {
        const uint32_t reg = cmd[0], value = cmd[1];
        cmd += 2;
        p[0] = reg;
        p[1] = value;
        p += 2;
        if (!noted(reg & 0xffffffu, value)) {
            if (careful && needs_more(reg & 0xffffffu)) {
                const int rest = (int)(end - cmd) / 2 + 1;
                pgx_i.cl->offset -= 2 * rest;
                return rest;
            }

            observe(reg, value);
        }
    } while (cmd != end);

    return 0;
}

static PGX_RARE int add_unusual(int cmd_no, const uint32_t* cmd) {
    if (!pgx_i.cl) {
        for (int i = 0; i < cmd_no; i++)
            pgx_cl_add_cmd(cmd[2 * i], cmd[2 * i + 1]);
        pgx_i_error(PGX_ERR_NO_BOUND_CL);
        return 0;
    }

    if (cmd_no <= 0)
        return 0;
    if (too_many(cmd_no))
        return -1;

    if (pgx_i.lost | pgx_i.left | pgx_i.own_words || pgx_i_translated())
        prepare(cmd_no, cmd);

    uint32_t* p = pgx_i_room(words_of(cmd_no));
    if (!p)
        return -1;

    copy_noted(p, cmd_no, cmd, false);

    return 0;
}

int pgx_cl_add_multiple_cmds(int cmd_no, uint32_t* cmd) {
    const pgx_cmdlist_t* cl = pgx_i.cl;
    if (cl && cmd_no > 0 && cmd_no <= (cl->size - cl->offset - PGX_CL_TAIL) / 2 && !(pgx_i.lost | pgx_i.left)) {
        const int rest = copy_noted((uint32_t*)cl->bo.base_virt + cl->offset, cmd_no, cmd, true);
        return rest ? add_unusual(rest, cmd + 2 * (cmd_no - rest)) : 0;
    }

    return add_unusual(cmd_no, cmd);
}

uint32_t* pgx_cl_get_space(int cmd_no) {
    if (cmd_no <= 0 || too_many(cmd_no))
        return 0;
    if (pgx_i.lost)
        pgx_i_restore(~PGX_LOST_GRAD); /* afterwards it could undo what the caller writes */
    pgx_i.left = 0;
    if (pgx_i_translated())
        pgx_i_whole_matrix();

    uint32_t* p = pgx_i_room(words_of(cmd_no));
    if (p) {
        pgx_i.cl->offset += 2 * cmd_no;
        pgx_i.bent = pgx_i.no_plain = pgx_i.matrix_off = true; /* the caller may write anything */
        pgx_i.prog_const0 |= PGX_RAW_CODE;
        forget_most();
        pgx_i.row_kept = false;
    }

    return p;
}

int pgx_cl_enough_space(int cmd_no) {
    const pgx_cmdlist_t* cl = pgx_i.cl;
    if (!cl) {
        pgx_i_error(PGX_ERR_NO_BOUND_CL);
        return -2;
    }

    const int words = words_of(cmd_no);
    if (cl->flags & PGX_CL_CIRCULAR)
        return words <= cl->sector_size - 4 ? 0 : -1;
    const bool full = (cl->flags & PGX_CL_FULL) != 0, grows = (cl->flags & PGX_CL_EXPANDABLE) != 0;
    if (!full && (grows || cl->offset + words < cl->size))
        return 0;

    pgx_i_error(grows ? PGX_ERR_CL_EXPANSION : PGX_ERR_NON_EXPANDABLE_CL_FULL);

    return -1;
}

/* Less than 20 commands fit, also into a list that would grow or begin again: the same answer as from the original. */
int pgx_cl_almost_full(pgx_cmdlist_t* cl) {
    if (!cl) {
        pgx_i_error(PGX_ERR_INVALID_CL);
        return 1;
    }

    return cl->size - cl->offset < 40;
}

/* ------------------------------------------------------------------ binding and submitting */
/* Without room for it the next list does what pgx_i_settle() would have done here, so that is no error. */
static bool can_settle(const pgx_cmdlist_t* cl) {
    return !(cl->flags & PGX_CL_FULL)
           && (cl->flags & (PGX_CL_EXPANDABLE | PGX_CL_CIRCULAR) || cl->offset + 12 <= cl->size);
}

/* The list is bound already and empty, and nothing is known that bind() would have to forget. */
PGX_INLINE bool still_new(const pgx_cmdlist_t* cl) {
    if (cl != pgx_i.root || (uint32_t)cl->offset | (uint32_t)cl->internal_submitted_id | cl->flags | pgx_i.imem_known
        || pgx_i.bent | pgx_i.no_plain || cl->next || pgx_i_dev.bent)
        return false;

    uint32_t more = 0;
    for (size_t i = 0; i < sizeof pgx_i.known / 4; i++)
        more |= pgx_i.known[i] & ~no_row[i];

    return !more;
}

static void bind(pgx_cmdlist_t* cl) {
    if (pgx_i.cl) {
        if (pgx_i.root->offset == pgx_i.root->internal_submitted_id)
            pgx_i.bent = false; /* nothing in this list has changed the matrix */
        if (can_settle(pgx_i.cl))
            pgx_i_settle();
    }

    pgx_i.root = pgx_i.cl = cl; /* what is "lost" stays lost in the new list */
    if (pgx_i_dev.bent) {
        pgx_i.bent = true;
        pgx_i_drop(PGX_REG_MATRIX(6)); /* not what has just been written into the list before */
    }

    if (cl && cl->offset == cl->internal_submitted_id)
        cl->flags = (cl->flags & ~PGX_CL_BENT) | (pgx_i.bent ? PGX_CL_BENT : 0);
    pgx_i_forget();
    /* continue where it was left */
    if (cl)
        while (pgx_i.cl->next && pgx_i.cl->next->offset > 0)
            pgx_i.cl = pgx_i.cl->next;
}

void pgx_cl_bind(pgx_cmdlist_t* cl) {
    if (!cl || !cl->bo.base_virt) {
        pgx_i_error(PGX_ERR_INVALID_CL);
        return; /* the one before stays bound */
    }

    if (!still_new(cl))
        bind(cl);
}

void pgx_cl_unbind(void) {
    bind(0);
}

pgx_cmdlist_t* pgx_cl_get_bound(void) {
    return pgx_i.root;
}

/* More than two sectors need 512 bytes each, otherwise there are fewer; 0: an error. The same rule as in the original.
 */
static int usable_sectors(const pgx_cmdlist_t* cl, int sectors) {
    if (sectors <= 2)
        return 2;

    const int bytes = cl->bo.size & ~7;
    if (bytes / sectors < 512) {
        sectors += sectors & 1;
        do
            sectors -= 2;
        while (sectors > 1 && bytes / sectors < 512);
    }

    if (sectors >= 2 && bytes % sectors == 0)
        return sectors;

    pgx_i_error(sectors < 2 ? PGX_ERR_INVALID_SECTORED_CL_SIZE : PGX_ERR_INVALID_CL_ALIGMENT);

    return 0;
}

static void bind_ring(pgx_cmdlist_t* cl, int sectors) {
    if (!cl || !cl->bo.base_virt) {
        pgx_i_error(PGX_ERR_INVALID_CL);
        return;
    }

    if (sectors != 1 && !(sectors = usable_sectors(cl, sectors)))
        return; /* the one before stays bound */

    if (!(cl->flags & PGX_CL_CIRCULAR) || cl->sectors != sectors) {
        const int size = cl->bo.size / 16 / sectors * 4;
        if (size < 8) {
            pgx_i_error(PGX_ERR_INVALID_SECTORED_CL_SIZE);
            return;
        }

        if (pgx_cl_wait(cl) != 0) {
            pgx_i_error(PGX_ERR_DRIVER_FAILURE);
            bind(0);
            return;
        }

        if (pgx_i.root == cl)
            bind(0); /* it may be writing into one of the pieces */
        free_pieces(cl);
        cl->flags = (cl->flags & ~(PGX_CL_EXPANDABLE | PGX_CL_FULL)) | PGX_CL_CIRCULAR;
        cl->sectors = sectors;
        cl->sector_size = size;
        for (int i = 0; i < sectors; i++)
            *sector_job(cl, i) = 0xffffffffu;
        cl->sector_id = 0;
        cl->offset = cl->internal_submitted_id = 0;
        cl->size = size - 4;
    }

    bind(cl);
}

void pgx_cl_bind_sectored_circular(pgx_cmdlist_t* cl, int sectors) {
    bind_ring(cl, pgx_i_max(sectors, 2));
}

void pgx_cl_bind_circular(pgx_cmdlist_t* cl) {
    bind_ring(cl, 1);
}

void pgx_cl_rewind(pgx_cmdlist_t* cl) {
    if (!cl) {
        pgx_i_error(PGX_ERR_INVALID_CL);
        return;
    }

    if (still_new(cl))
        return;

    if (cl->flags & PGX_CL_CIRCULAR) {
        cl->offset = cl->internal_submitted_id; /* only what the GPU has not got yet */
        cl->size = ((int)cl->sector_id + 1) * cl->sector_size - 4;
        cl->flags &= ~PGX_CL_FULL;
    } else {
        for (pgx_cmdlist_t* p = cl; p; p = p->next) {
            p->offset = 0;
            p->size = p->bo.size / 8 * 2;
            p->flags &= ~PGX_CL_FULL;
        }
    }

    if (pgx_i.root != cl)
        return;
    if (!(cl->flags & PGX_CL_CIRCULAR))
        pgx_i.no_plain = pgx_i.bent = false; /* the commands that would have caused it are gone */
    if (cl->flags & PGX_CL_CIRCULAR || cl->internal_submitted_id || pgx_i_dev.bent) {
        bind(cl);
        return;
    }

    pgx_i.cl = cl; /* the same in short */
    cl->flags &= ~PGX_CL_BENT;
    forget_most();
    no_perspective();
}

/* Set the lengths of the pieces and make the list visible to the GPU. */
void pgx_i_close(pgx_cmdlist_t* cl) {
    for (; cl; cl = cl->next) {
        pgx_cmdlist_t* n = cl->next;
        if (n && n->offset > 0)
            ((uint32_t*)cl->bo.base_virt)[cl->offset - 1] = (uint32_t)n->offset;
        flush(&cl->bo, 0, cl->offset);
        if (!n || n->offset <= 0)
            break;
    }
}

/* A circular list has submitted sectors by itself and another list comes next: what pgx_i_settle() would write goes
   directly into the ring. */
static void settle_ring(void) {
    static const pgx_word plain = PGX_I_PLAIN;
    /* The commands that are still waiting in the list may change it again. */
    const bool waiting = pgx_i.root->offset > pgx_i.root->internal_submitted_id;
    if (pgx_i.bent) {
        keep_row();
        pgx_i.bent = waiting;
        enqueue(PGX_REG_MATRIX(6), 0, PGX_REG_MATRIX(7), 0, 0);
        enqueue(PGX_REG_MATRIX(8), 0x3f800000u, PGX_CMD_NOP, 0, 0);
        pgx_i_dev.bent = 0;
    }

    if (pgx_i.no_plain) {
        pgx_i.no_plain = waiting;
        if (!(pgx_i.prog_const0 & PGX_RAW_CODE) || own_at_end())
            pgx_i.lost |= PGX_LOST_BLEND; /* the program that used the word may still be the active one */
        enqueue(PGX_REG_IMEM_ADDR, PGX_I_PLAIN_AT, PGX_REG_IMEM_LOW, plain.lo, 0);
        enqueue(PGX_REG_IMEM_HIGH, plain.hi, PGX_CMD_NOP, 0, 0);
    }
}

static void submit_list(pgx_cmdlist_t* cl, int irq) {
    if (!cl || !cl->bo.base_virt) {
        pgx_i_error(PGX_ERR_INVALID_CL);
        return;
    }

    if (pgx_i.no_plain || pgx_i.bent) {
        if (pgx_i.root == cl) {
            /* The matrix stays, see submit(): writing registers behind the last drawing would wait for it. */
            if (pgx_i.no_plain)
                settle_plain();
        } else if (pgx_i.root && pgx_i.root->flags & PGX_CL_CIRCULAR)
            settle_ring();
    }

    if (cl->flags & PGX_CL_CIRCULAR)
        circular_submit(cl, irq);
    else if (cl->offset > 0) {
        pgx_i_close(cl);
        const int32_t id = submit((uint32_t)cl->bo.base_phys, cl->offset, irq, !(cl->flags & PGX_CL_BENT),
                                  pgx_i.root == cl && pgx_i.bent);
        if (id >= 0)
            cl->submission_id = id;
        else
            pgx_i_forget();
    }

    if (pgx_i.root != cl)
        pgx_i_forget(); /* the bound list is executed after this one */
}

void pgx_cl_submit(pgx_cmdlist_t* cl) {
    submit_list(cl, 1);
}

void pgx_cl_submit_no_irq(pgx_cmdlist_t* cl) {
    submit_list(cl, 0);
}

int pgx_cl_wait(pgx_cmdlist_t* cl) {
    if (!cl) {
        pgx_i_error(PGX_ERR_INVALID_CL);
        return -1;
    }

    return cl->submission_id < 0 || pgx_i_done(cl->submission_id) ? 0 : pgx_wait_irq_cl(cl->submission_id);
}

void pgx_cl_branch(pgx_cmdlist_t* cl) {
    if (!cl || !cl->bo.base_virt || cl == pgx_i.root || cl->offset <= 0) { /* an empty list is an error as well */
        pgx_i_error(PGX_ERR_INVALID_CL);
        return;
    }

    pgx_i_settle(); /* what follows belongs to somebody else */
    pgx_i_close(cl);
    uint32_t* p = pgx_i_room(4);
    if (!p)
        return;

    p[0] = PGX_REG_CMDADDR;
    p[1] = (uint32_t)cl->bo.base_phys;
    p[2] = PGX_CMD_CALL | PGX_REG_CMDSIZE;
    p[3] = (uint32_t)cl->offset;
    pgx_i.cl->offset += 4;
    pgx_i_forget();
}

void pgx_cl_jump(pgx_cmdlist_t* cl) {
    if (!cl || !cl->bo.base_virt || cl == pgx_i.root || cl->offset <= 0) { /* an empty list is an error as well */
        pgx_i_error(PGX_ERR_INVALID_CL);
        return;
    }

    pgx_i_settle(); /* what follows belongs to somebody else */
    pgx_i_close(cl);
    uint32_t* p = pgx_i_room(4);
    if (!p)
        return;

    p[0] = PGX_REG_CMDADDR;
    p[1] = (uint32_t)cl->bo.base_phys;
    p[2] = PGX_REG_CMDSIZE;
    p[3] = (uint32_t)cl->offset;
    pgx_i.cl->offset += 4;
    pgx_i_forget();
}

void pgx_cl_return(void) {
    if (!pgx_i.cl)
        return; /* no error, as in the original library */

    if (can_settle(pgx_i.cl))
        pgx_i_settle();
    pgx_i_cmd(PGX_CMD_RETURN, 0);
    pgx_i_forget();
}

/* ------------------------------------------------------------------ programs */
/* Are these words in the program memory, beginning at word s? */
PGX_INLINE bool loaded(int s, const pgx_word* w, int n) {
    const uint32_t all = n < 32 ? (1u << n) - 1 : ~0u;
    if ((pgx_i.imem_known >> s & all) != all)
        return false;

    const pgx_word* at = &pgx_i.imem[s];
    for (int i = 0; i < n; i++) {
        if (at[i].lo != w[i].lo || at[i].hi != w[i].hi)
            return false;
    }

    return true;
}

PGX_INLINE int place_for(int n) {
    return pgx_i.imem_next + n < PGX_I_WORDS ? pgx_i.imem_next : 0;
}

/* a few words behind those loaded last */
static int load(const pgx_word* w, int n) {
    const int at = place_for(n);
    uint32_t* p = pgx_i_room(2 + 4 * n);
    if (!p)
        return at;

    p[0] = PGX_REG_IMEM_ADDR;
    p[1] = (uint32_t)at;
    p += 2;
    pgx_word* to = &pgx_i.imem[at];
    const pgx_word* const end = w + n;
    do {
        const pgx_word next = *w++;
        p[0] = PGX_REG_IMEM_LOW;
        p[1] = next.lo;
        p[2] = PGX_REG_IMEM_HIGH;
        p[3] = next.hi;
        p += 4;
        *to++ = next;
    } while (w != end);

    pgx_i_end(p);
    pgx_i.imem_known |= ((1u << n) - 1) << at;
    pgx_i.imem_next = at + n;
    pgx_i.imem_last = at;

    return at;
}

/* any number of them */
static PGX_RARE int load_long(const pgx_word* w, int n) {
    const int at = place_for(n);
    pgx_word* to = &pgx_i.imem[at];
    int left = n, part = pgx_i_min(n, PGX_I_AT_ONCE);
    uint32_t* p = pgx_i_room(2 + 4 * part);
    if (!p)
        return at;

    pgx_i_put(&p, PGX_REG_IMEM_ADDR, (uint32_t)at);
    for (;;) {
        for (int i = 0; i < part; i++) {
            const pgx_word next = *w++;
            p[0] = PGX_REG_IMEM_LOW;
            p[1] = next.lo;
            p[2] = PGX_REG_IMEM_HIGH;
            p[3] = next.hi;
            p += 4;
            *to++ = next;
        }

        pgx_i_end(p);
        left -= part;
        pgx_i.imem_known |= ((1u << part) - 1) << (at + n - left - part);
        if (!left)
            break;

        part = pgx_i_min(left, PGX_I_AT_ONCE);
        p = pgx_i_room(4 * part);
        if (!p)
            return at;
    }

    pgx_i.imem_next = at + n;
    pgx_i.imem_last = at;
    if (n == PGX_I_WORDS)
        pgx_i.no_plain = true;

    return at;
}

int pgx_i_program(const pgx_word* w, int n) {
    static const pgx_word plain = PGX_I_PLAIN;
    const int size = PGX_I_WORDS;
    if (n > size)
        return -1;

    if (n == 1 && w->lo == plain.lo && w->hi == plain.hi) {
        if (pgx_i.no_plain) {
            const uint32_t lost = pgx_i.lost;
            settle_plain();
            pgx_i.lost = lost; /* the caller chooses another program now, and may be in the middle of a shape */
        }

        return (int)PGX_I_PLAIN_AT;
    }

    if (!pgx_i.imem_known && n <= PGX_I_AT_ONCE)
        return load(w, n);

    const int last = pgx_i.imem_last;
    const uint32_t lo = w->lo;
    if (pgx_i.imem[last].lo == lo && last + n <= size && loaded(last, w, n))
        return last;

    for (int s = 0; s + n <= size && pgx_i.imem_known >> s; s++) {
        if (pgx_i.imem[s].lo == lo && loaded(s, w, n)) {
            pgx_i.imem_last = s;
            return s;
        }
    }

    return n <= PGX_I_AT_ONCE ? load(w, n) : load_long(w, n);
}

void pgx_i_code(uint32_t ptr) {
    uint32_t* p = pgx_i_room(4);
    if (!p)
        return;

    pgx_i_keep_code(&p, ptr);
    pgx_i_end(p);
}

/* ------------------------------------------------------------------ breakpoints and hold signals */
static int breakpoint;

void pgx_brk_enable(void) {
    pgx_reg_write(PGX_REG_BREAKPOINT_MASK, 0xffff);
}

void pgx_brk_disable(void) {
    pgx_reg_write(PGX_REG_BREAKPOINT_MASK, 0);
}

int pgx_brk_add(void) {
    breakpoint = breakpoint >= 0xffff ? 1 : breakpoint + 1;
    pgx_i_cmd(PGX_CMD_HOLD | PGX_REG_BREAKPOINT, (uint32_t)breakpoint);
    pgx_i_cmd(0xff800000u | PGX_REG_INTERRUPT, 1);
    return breakpoint;
}

/* Breakpoints before the wanted one are passed. */
int pgx_brk_wait(int brk_id) {
    if (!pgx_reg_read(PGX_REG_BREAKPOINT_MASK))
        return 0; /* switched off */

    for (;;) {
        const int reached = (int)pgx_reg_read(PGX_REG_BREAKPOINT);
        if (reached && (brk_id <= 0 || reached == brk_id))
            return reached;

        if (reached)
            pgx_brk_continue();
        else {
            const int error = pgx_wait_irq_brk(brk_id);
            if (error < 0)
                return error;
        }
    }
}

void pgx_brk_continue(void) {
    if (pgx_reg_read(PGX_REG_BREAKPOINT))
        pgx_reg_write(PGX_REG_BREAKPOINT, 0);
}

static void hold(uint32_t set, uint32_t clear) {
    pgx_reg_write(PGX_REG_HOLD, (pgx_reg_read(PGX_REG_HOLD) | set) & ~clear);
}

void pgx_ext_hold_enable(uint32_t n) {
    if (n < 4)
        hold(1u << (4 + n), 0);
}

void pgx_ext_hold_disable(uint32_t n) {
    if (n < 4)
        hold(0, 1u << (4 + n));
}

void pgx_ext_hold_irq_enable(uint32_t n) {
    if (n < 4)
        hold(1u << (8 + n), 0);
}

void pgx_ext_hold_irq_disable(uint32_t n) {
    if (n < 4)
        hold(0, 1u << (8 + n));
}

void pgx_ext_hold_assert_imm(uint32_t n) {
    if (n < 4)
        hold(1u << n, 0);
}

void pgx_ext_hold_deassert_imm(uint32_t n) {
    if (n < 4)
        hold(0, 1u << n);
}

void pgx_ext_hold_assert(uint32_t n, int stop) {
    if (pgx_i.cl)
        pgx_i_cmd((stop ? 0x08000000u : 0u) | PGX_REG_HOLD, n < 4 ? 0x10001u << n : 0);
}

void pgx_ext_hold_deassert(uint32_t n) {
    if (pgx_i.cl)
        pgx_i_cmd(PGX_REG_HOLD, n < 4 ? 0x10000u << n : 0);
}

/* ------------------------------------------------------------------ allocator
   First fit, with the same addresses as in the original library: every block begins with a header that takes one unit
   of the alignment. The first unit of the pool belongs to the pool itself. */
typedef struct block_s {
    struct block_s* next; /* the next free one, in the order of the addresses */
    int32_t size;         /* without the header */
    uint32_t state;
} block_t;

/* also found in the memory of a pool that another program has set up */
#define BLOCK_FREE 0x50475846u
#define BLOCK_USED 0x50475855u
#define BLOCK_POOL 0x50475850u

typedef struct pool_s {
    uint8_t* virt;
    uintptr_t phys;
    uint32_t size, align;
    block_t* first; /* the unit that belongs to the pool: no memory, its "next" is the first free block. 0: cannot be
                       used */
} pool_t;

#define POOLS 8
static pool_t pools[POOLS];

static uint32_t rounded_up(uint32_t x, uint32_t unit) {
    const uint32_t rest = x % unit;
    return rest ? x + unit - rest : x;
}

int pgx_malloc_init_pool_aligned(int pool, void* base_virt, uintptr_t base_phys, int size, int reset, int alignment) {
    if (pool < 0 || pool >= POOLS)
        return -1;

    /* a header has to fit, and its words have to be aligned */
    const uint32_t align = alignment < 16 ? 16 : rounded_up((uint32_t)alignment, 4);
    const uint32_t skip = rounded_up((uint32_t)(uintptr_t)base_virt, align) - (uint32_t)(uintptr_t)base_virt;
    pool_t* p = &pools[pool];
    p->align = align;
    p->virt = base_virt;
    p->phys = base_phys;
    p->size = (uint32_t)size;
    p->first = 0;
    if (!base_virt || size < 0 || (uint32_t)size < skip + 2 * align)
        return 0; /* no error in the original library, but there is no memory */

    block_t* const own = (block_t*)((uint8_t*)base_virt + skip);
    block_t* const first = (block_t*)((uint8_t*)own + align);
    if (reset || own->state != BLOCK_POOL || (first->state != BLOCK_FREE && first->state != BLOCK_USED)) {
        own->next = first;
        own->size = 0;
        own->state = BLOCK_POOL;
        first->next = 0;
        first->size = (int32_t)((uint32_t)size - skip - 2 * align);
        first->state = BLOCK_FREE;
    }

    p->first = own;

    return 0;
}

int pgx_malloc_init_pool(int pool, void* base_virt, uintptr_t base_phys, int size, int reset) {
    return pgx_malloc_init_pool_aligned(pool, base_virt, base_phys, size, reset, 16);
}

void* pgx_malloc_pool(int pool, int size) {
    if (pool < 0 || pool >= POOLS || !pools[pool].first)
        return 0;

    const pool_t* const p = &pools[pool];
    const int32_t head = (int32_t)p->align;
    if (size > (int32_t)p->size)
        return 0;

    const int32_t n = size <= head ? head : (int32_t)rounded_up((uint32_t)size, p->align);
    void* r = 0;
    pgx_mutex_lock(PGX_MUTEX_MALLOC);
    block_t* last = p->first;
    for (block_t* b = last->next; b; last = b, b = b->next) {
        if (b->size < n)
            continue;

        if (b->size > n + head) {
            block_t* const rest = (block_t*)((uint8_t*)b + head + n);
            rest->next = b->next;
            rest->size = b->size - n - head;
            rest->state = BLOCK_FREE;
            last->next = rest;
            b->size = n;
        } else {
            last->next = b->next;
        }

        b->state = BLOCK_USED;
        r = (uint8_t*)b + head;
        break;
    }

    pgx_mutex_unlock(PGX_MUTEX_MALLOC);

    return r;
}

static const pool_t* pool_of(const void* a) {
    for (int i = 0; i < POOLS; i++)
        if (pools[i].first && (uintptr_t)a - (uintptr_t)pools[i].virt < pools[i].size)
            return &pools[i];
    return 0;
}

void pgx_free(void* ptr) {
    const pool_t* const p = ptr ? pool_of(ptr) : 0;
    if (!p)
        return;

    const int32_t head = (int32_t)p->align;
    block_t* const b = (block_t*)((uint8_t*)ptr - head);
    if (b <= p->first || ((uintptr_t)ptr & 3u) || b->state != BLOCK_USED) /* nothing that came from there */
        return;

    pgx_mutex_lock(PGX_MUTEX_MALLOC);
    block_t* last = p->first;
    while (last->next && last->next < b)
        last = last->next;

    block_t* const next = last->next;
    b->state = BLOCK_FREE;
    b->next = next;
    if (next && (uint8_t*)b + head + b->size == (uint8_t*)next) {
        b->size += head + next->size;
        b->next = next->next;
        next->state = 0;
    }

    if (last != p->first && (uint8_t*)last + head + last->size == (uint8_t*)b) {
        last->size += head + b->size;
        last->next = b->next;
        b->state = 0;
    } else {
        last->next = b;
    }

    pgx_mutex_unlock(PGX_MUTEX_MALLOC);
}

/* 0 for addresses outside of all pools, as in the original library */
uintptr_t pgx_virt2phys(void* addr) {
    const pool_t* p = pool_of(addr);
    return p ? p->phys + ((uintptr_t)addr - (uintptr_t)p->virt) : 0;
}

void* pgx_phys2virt(uintptr_t addr) {
    for (int i = 0; i < POOLS; i++)
        if (pools[i].first && addr - pools[i].phys < pools[i].size)
            return pools[i].virt + (addr - pools[i].phys);
    return 0;
}
