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
        memset(p, 0, n);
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
    if (reset) {
        memset(rb->bo.base_virt, 0, (size_t)rb->bo.size);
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

    static const pgx_word plain = PGX_I_PLAIN;
    pgx_reg_write(PGX_REG_IMEM_ADDR, PGX_I_PLAIN_AT);
    pgx_reg_write(PGX_REG_IMEM_LOW, plain.lo);
    pgx_reg_write(PGX_REG_IMEM_HIGH, plain.hi);
}

static void init_context(void) {
    static const pgx_i_context start = START;
    pgx_i = start;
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
    pgx_i_dev.vg = (pgx_i_dev.configh & PGX_CONFIGH_VG) != 0;
    pgx_i_dev.radial = (pgx_i_dev.configh & PGX_CONFIGH_RADIAL) != 0;
    pgx_i_dev.words = pgx_i_dev.vg ? 32 : 16;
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

    start_registers();
    pgx_i_forget();
    pgx_i.lost = PGX_LOST_ALL;
    pgx_i.left = pgx_i.left_blend = 0;

    return 0;
}

const char* pgx_get_sw_device_name(void) {
    return !pgx_i_dev.ready ? "none" : pgx_i_dev.vg ? "pico, 32 words, vector unit" : "pico, 16 words";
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

/* The next entry of the ring: the commands a and b, then the number of the job, then an interrupt if wanted */
static int32_t enqueue(uint32_t reg_a, uint32_t a, uint32_t reg_b, uint32_t b, int irq) {
    pgx_ringbuffer_t* rb = pgx_i_dev.rb;
    if (!rb) {
        pgx_i_error(PGX_ERR_NO_INIT);
        return -1;
    }

    pgx_mutex_lock(PGX_MUTEX_RB);
    int32_t id = (rb->last_submission_id + 1) & PGX_SUBMISSION_ID_MASK;
    /* The ring must not run into jobs that have not been fetched yet. Two slots stay free: the next one, and the one
       being executed. */
    int32_t old = (id - (pgx_i_dev.slots - 2)) & PGX_SUBMISSION_ID_MASK;
    const int32_t most = pgx_i_dev.slots - 3;
    if (((rb->last_submission_id - pgx_i_dev.seen) & PGX_SUBMISSION_ID_MASK) > most) {
        pgx_i_dev.seen = (int32_t)pgx_reg_read(PGX_REG_CLID); /* slow, hence only if necessary */
        if (((rb->last_submission_id - pgx_i_dev.seen) & PGX_SUBMISSION_ID_MASK) > most && pgx_wait_irq_cl(old) != 0) {
            pgx_mutex_unlock(PGX_MUTEX_RB);
            pgx_i_error(PGX_ERR_DRIVER_FAILURE);
            return -1;
        }
    }

    uint32_t* p = (uint32_t*)rb->bo.base_virt + rb->offset;
    if (p[0] != reg_a)
        p[0] = reg_a;
    p[1] = a;
    if (p[2] != reg_b)
        p[2] = reg_b;
    p[3] = b;
    p[5] = (uint32_t)id;
    p[7] = irq ? 1 : 0;
    const uint32_t stop = p[9] | 4u;
    flush(&rb->bo, rb->offset, ENTRY);
    pgx_reg_write(PGX_REG_CMDRINGSTOP, ((uint32_t)rb->bo.base_phys + 4u * (uint32_t)rb->offset + 16u) | 4u);
    pgx_reg_write(PGX_REG_CMDRINGSTOP, stop);

    rb->offset = pgx_i_dev.next;
    rb->last_submission_id = id;
    prepare_entry(rb);
    pgx_mutex_unlock(PGX_MUTEX_RB);

    return id;
}

static int32_t submit(uint32_t address, int words, int irq) {
    return enqueue(PGX_REG_CMDADDR, address, PGX_CMD_CALL | PGX_REG_CMDSIZE, (uint32_t)words, irq);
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
    enqueue(PGX_REG_CLID, (uint32_t)id, PGX_CMD_NOP, 0, 1);
}

int pgx_rb_submit_cmdlist2(uintptr_t address, int words) {
    if (words <= 0)
        return -1;

    const int id = submit((uint32_t)address, words, 0);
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
    if (!bo || !bo->base_virt || bo->size < 32) {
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
    if (!cl)
        return;
    if (pgx_i.root == cl)
        pgx_cl_unbind();
    free_pieces(cl);
    if (cl->bo.base_virt)
        pgx_buffer_destroy(&cl->bo);
    memset(cl, 0, sizeof *cl);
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
    int32_t id = submit((uint32_t)cl->bo.base_phys + 4u * (uint32_t)from, n, irq);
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

void pgx_i_forget(void) {
    if (pgx_i.lost & PGX_LOST_ROW && pgx_i.known[PGX_REG_MATRIX(0) / 128] & ROW_0_TO_1)
        pgx_i.lost &= ~PGX_LOST_ROW;
    pgx_i_clear(pgx_i.known, sizeof pgx_i.known);
    pgx_i.imem_known = 0;
    pgx_i.imem_next = 0;
    pgx_i.epoch++;

    if (!pgx_i.bent) {
        uint32_t* row = &pgx_i.shadow[PGX_REG_MATRIX(6) / 4];
        row[0] = row[1] = 0;
        row[2] = 0x3f800000u;
        pgx_i.known[PGX_REG_MATRIX(6) / 128] |= 3u << (PGX_REG_MATRIX(6) / 4 & 31);
        pgx_i.known[PGX_REG_MATRIX(8) / 128] |= 1u << (PGX_REG_MATRIX(8) / 4 & 31);
    }
}

/* The matrix may be one of the user, who expects it to stay. Nothing is known of the other rows from here on, which
   later shows whether another matrix has been set. */
static void keep_row(void) {
    const uint32_t* row = &pgx_i.shadow[PGX_REG_MATRIX(6) / 4];
    if (!(pgx_i.known[PGX_REG_MATRIX(6) / 128] >> (PGX_REG_MATRIX(6) / 4 & 31) & 1u))
        return;

    for (int i = 0; i < 3; i++)
        pgx_i.row[i] = row[i];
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
    if (!(pgx_i.prog_const0 & PGX_RAW_CODE))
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

/* Words that always fit, with the jump, into another piece: the smallest has twice as many. */
#define LARGEST 256

static bool expand(void) {
    pgx_cmdlist_t *cl = pgx_i.cl, *n = cl->next;
    if (!n) {
        n = (pgx_cmdlist_t*)pgx_i_alloc(sizeof *n);
        if (!n)
            return false;

        int size = pgx_i_min(cl->bo.size * 2, 16384);
        *n = pgx_cl_create_sized(size);
        if (!n->bo.base_virt) {
            pgx_host_free(n);
            return false;
        }

        n->flags = PGX_CL_EXPANDABLE | PGX_CL_OWNED;
        n->root = pgx_i.root;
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

    if (cl->flags & PGX_CL_FULL) {
        if (cl->flags & PGX_CL_CIRCULAR)
            pgx_i_error(PGX_ERR_NON_EXPANDABLE_CL_FULL);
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
        } else if (tail && words + tail <= LARGEST && expand()) {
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

PGX_FAST void pgx_i_set_any(uint32_t reg, uint32_t value) {
    uint32_t* p;
    if (pgx_i_filtered(reg)) {
        if (pgx_i.known[reg / 128] >> (reg / 4 & 31) & 1u && pgx_i.shadow[reg / 4] == value)
            return;

        p = pgx_i_room_state(2); /* a new list may begin here, after which nothing is known */
        if (!p)
            return;

        pgx_i_note(reg, value);
    } else if (!(p = pgx_i_room_state(2)))
        return;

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
    if (r == PGX_REG_CODEPTR)
        pgx_i.prog_const0 |=
            PGX_RAW_CODE; /* a program of the user is active; the library must not load its own again */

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
    if (!pgx_i.cl)
        return; /* no error, as in the original library */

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

int pgx_cl_add_multiple_cmds(int cmd_no, uint32_t* cmd) {
    if (cmd_no <= 0)
        return 0;

    for (int i = 0; pgx_i.lost && i < cmd_no; i++)
        restore_before(cmd[2 * i]);
    for (int i = 0; pgx_i.left && i < cmd_no; i++)
        left_no_more(cmd[2 * i]);
    for (int i = 0; pgx_i_translated() && i < cmd_no; i++)
        if (of_matrix(cmd[2 * i] & 0xffffffu))
            pgx_i_whole_matrix();

    uint32_t* p = pgx_i_room(words_of(cmd_no));
    if (!p)
        return -1;

    pgx_i_copy(p, cmd, 8u * (size_t)cmd_no);
    pgx_i.cl->offset += 2 * cmd_no;
    for (int i = 0; i < cmd_no; i++)
        if (!noted(cmd[2 * i] & 0xffffffu, cmd[2 * i + 1]))
            observe(cmd[2 * i], cmd[2 * i + 1]);

    return 0;
}

uint32_t* pgx_cl_get_space(int cmd_no) {
    if (cmd_no <= 0)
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
        pgx_i_forget();
    }

    return p;
}

int pgx_cl_enough_space(int cmd_no) {
    const pgx_cmdlist_t* cl = pgx_i.cl;
    if (!cl || cl->flags & PGX_CL_FULL)
        return -1;

    const int words = words_of(cmd_no);
    if (cl->flags & PGX_CL_CIRCULAR)
        return words <= cl->sector_size - 4 ? 0 : -1;
    if (cl->flags & PGX_CL_EXPANDABLE && words + TAIL <= LARGEST)
        return 0;

    return cl->offset + words + (cl->flags & PGX_CL_EXPANDABLE ? TAIL : 0) <= cl->size ? 0 : -1;
}

int pgx_cl_almost_full(pgx_cmdlist_t* cl) {
    if (!cl || cl->flags & (PGX_CL_CIRCULAR | PGX_CL_EXPANDABLE))
        return 0;
    return cl->size - cl->offset < cl->size / 8 ? 1 : 0;
}

/* ------------------------------------------------------------------ binding and submitting */
static void bind(pgx_cmdlist_t* cl) {
    if (pgx_i.cl)
        pgx_i_settle();
    pgx_i.root = pgx_i.cl = cl; /* what is "lost" stays lost in the new list */
    pgx_i_forget();
    /* continue where it was left */
    if (cl)
        while (pgx_i.cl->next && pgx_i.cl->next->offset > 0)
            pgx_i.cl = pgx_i.cl->next;
}

void pgx_cl_bind(pgx_cmdlist_t* cl) {
    if (!cl || !cl->bo.base_virt) {
        pgx_i_error(PGX_ERR_INVALID_CL);
        bind(0);
        return;
    }

    bind(cl);
}

void pgx_cl_unbind(void) {
    bind(0);
}

pgx_cmdlist_t* pgx_cl_get_bound(void) {
    return pgx_i.root;
}

void pgx_cl_bind_sectored_circular(pgx_cmdlist_t* cl, int sectors) {
    if (!cl || !cl->bo.base_virt) {
        pgx_i_error(PGX_ERR_INVALID_CL);
        bind(0);
        return;
    }

    if (!(cl->flags & PGX_CL_CIRCULAR) || cl->sectors != sectors) {
        int size = sectors > 0 ? cl->bo.size / 16 / sectors * 4 : 0;
        if (sectors < 1 || sectors > 16 || size < 64) {
            pgx_i_error(PGX_ERR_INVALID_SECTORED_CL_SIZE);
            bind(0);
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

void pgx_cl_bind_circular(pgx_cmdlist_t* cl) {
    pgx_cl_bind_sectored_circular(cl, 1);
}

void pgx_cl_rewind(pgx_cmdlist_t* cl) {
    if (!cl) {
        pgx_i_error(PGX_ERR_INVALID_CL);
        return;
    }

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

    if (pgx_i.root == cl) {
        if (!(cl->flags & PGX_CL_CIRCULAR))
            pgx_i.no_plain = pgx_i.bent = false; /* the commands that would have caused it are gone */
        bind(cl);
    }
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
    }

    if (pgx_i.no_plain) {
        pgx_i.no_plain = waiting;
        if (!(pgx_i.prog_const0 & PGX_RAW_CODE))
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
        if (pgx_i.root == cl)
            pgx_i_settle();
        else if (pgx_i.root && pgx_i.root->flags & PGX_CL_CIRCULAR)
            settle_ring();
    }

    if (cl->flags & PGX_CL_CIRCULAR)
        circular_submit(cl, irq);
    else if (cl->offset > 0) {
        pgx_i_close(cl);
        const int32_t id = submit((uint32_t)cl->bo.base_phys, cl->offset, irq);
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
    if (!cl || !cl->bo.base_virt || cl == pgx_i.root || cl->flags & PGX_CL_CIRCULAR) {
        pgx_i_error(PGX_ERR_INVALID_CL);
        return;
    }

    if (cl->offset <= 0)
        return;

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
    if (!cl || !cl->bo.base_virt || cl == pgx_i.root || cl->flags & PGX_CL_CIRCULAR) {
        pgx_i_error(PGX_ERR_INVALID_CL);
        return;
    }

    if (cl->offset <= 0) {
        pgx_cl_return();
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
    pgx_i_settle();
    pgx_i_cmd(PGX_CMD_RETURN, 0);
    pgx_i_forget();
}

/* ------------------------------------------------------------------ programs */
/* Are these words in the program memory, beginning at word s? */
PGX_INLINE bool loaded(int s, const pgx_word* w, int n, int size) {
    if (s + n > size || pgx_i.imem[s].hi != w[0].hi)
        return false;

    for (int i = 0; i < n; i++) {
        if (!(pgx_i.imem_known >> (s + i) & 1u) || pgx_i.imem[s + i].lo != w[i].lo || pgx_i.imem[s + i].hi != w[i].hi)
            return false;
    }

    return true;
}

int pgx_i_program(const pgx_word* w, int n) {
    static const pgx_word plain = PGX_I_PLAIN;
    const int size = pgx_i_dev.words;
    if (n > size)
        return -1;

    if (n == 1 && w->lo == plain.lo && w->hi == plain.hi) {
        if (pgx_i.no_plain)
            settle_plain();
        return (int)PGX_I_PLAIN_AT;
    }

    if (loaded(pgx_i.imem_last, w, n, size))
        return pgx_i.imem_last;

    for (int s = 0; s + n <= size && pgx_i.imem_known >> s; s++) {
        if (loaded(s, w, n, size)) {
            pgx_i.imem_last = s;
            return s;
        }
    }

    int at = pgx_i.imem_next + n < size ? pgx_i.imem_next : 0;
    uint32_t* p = pgx_i_room(2 + 4 * pgx_i_min(n, PGX_I_AT_ONCE));
    if (!p)
        return at;

    pgx_i_put(&p, PGX_REG_IMEM_ADDR, (uint32_t)at);
    for (int i = 0; i < n; i++) {
        if (i && i % PGX_I_AT_ONCE == 0) {
            pgx_i_end(p);
            p = pgx_i_room(4 * pgx_i_min(n - i, PGX_I_AT_ONCE));
            if (!p)
                return at;
        }

        pgx_i_put(&p, PGX_REG_IMEM_LOW, w[i].lo);
        pgx_i_put(&p, PGX_REG_IMEM_HIGH, w[i].hi);
        pgx_i.imem[at + i] = w[i];
        pgx_i.imem_known |= 1u << (at + i);
    }

    pgx_i_end(p);
    pgx_i.imem_next = at + n;
    pgx_i.imem_last = at;
    if (n == size)
        pgx_i.no_plain = true;

    return at;
}

void pgx_i_code(uint32_t ptr) {
    uint32_t* p = pgx_i_room(4);
    if (!p)
        return;

    pgx_i_keep(&p, PGX_REG_CODEPTR, ptr);
    if (pgx_i_dev.vg)
        pgx_i_keep(&p, PGX_REG_CODEPTR2, ptr); /* only if CODEPTR was left out and CODEPTR2 differs */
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

int pgx_brk_wait(int brk_id) {
    return pgx_wait_irq_brk(brk_id);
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
   Every block begins with a header; the headers form a list in address order. */
typedef struct block {
    struct block* next;
    uint32_t size, used, pool;
} block; /* size without the header */

typedef struct pool_s {
    uint8_t* virt;
    uintptr_t phys;
    uint32_t size, align;
    block* first;
} pool_t;

#define POOLS 4
static pool_t pools[POOLS];
#define HEAD_OF(align) (((uint32_t)sizeof(block) + (align) - 1u) & ~((align) - 1u))
#define HEAD(p)        HEAD_OF((p)->align)

int pgx_malloc_init_pool_aligned(int pool, void* base_virt, uintptr_t base_phys, int size, int reset, int alignment) {
    if (pool < 0 || pool >= POOLS || !base_virt || alignment <= 0 || alignment & (alignment - 1)) {
        pgx_i_error(PGX_ERR_GFX_MEMORY_INIT);
        return -1;
    }

    pool_t* p = &pools[pool];
    uint32_t align = pgx_max2((uint32_t)alignment, 16u),
             skip = (align - (uint32_t)((uintptr_t)base_virt & (align - 1u))) & (align - 1u);
    if (!reset && p->first && p->virt == (uint8_t*)base_virt + skip)
        return 0;
    if (size < 0 || (uint32_t)size < skip + 2u * HEAD_OF(align)) {
        pgx_i_error(PGX_ERR_GFX_MEMORY_INIT);
        return -1;
    }

    p->align = align;
    p->virt = (uint8_t*)base_virt + skip;
    p->phys = base_phys + skip;
    p->size = ((uint32_t)size - skip) & ~(align - 1u);
    /* the user area of a block is aligned because header and sizes are multiples of the alignment */
    p->first = (block*)p->virt;
    p->first->next = 0;
    p->first->size = p->size - HEAD(p);
    p->first->used = 0;
    p->first->pool = (uint32_t)pool;

    return 0;
}

int pgx_malloc_init_pool(int pool, void* base_virt, uintptr_t base_phys, int size, int reset) {
    return pgx_malloc_init_pool_aligned(pool, base_virt, base_phys, size, reset, 32);
}

void* pgx_malloc_pool(int pool, int size) {
    if (pool < 0 || pool >= POOLS || !pools[pool].first || size <= 0) {
        pgx_i_error(PGX_ERR_OUT_OF_GFX_MEMORY);
        return 0;
    }

    pool_t* p = &pools[pool];
    uint32_t n = ((uint32_t)size + p->align - 1u) & ~(p->align - 1u), head = HEAD(p);
    void* r = 0;
    pgx_mutex_lock(PGX_MUTEX_MALLOC);
    for (block* b = p->first; b; b = b->next) {
        if (b->used || b->size < n)
            continue;
        if (b->size >= n + head + p->align) {
            block* rest = (block*)((uint8_t*)b + head + n);
            rest->next = b->next;
            rest->size = b->size - n - head;
            rest->used = 0;
            rest->pool = b->pool;
            b->next = rest;
            b->size = n;
        }

        b->used = 1;
        r = (uint8_t*)b + head;
        break;
    }

    pgx_mutex_unlock(PGX_MUTEX_MALLOC);
    if (!r)
        pgx_i_error(PGX_ERR_OUT_OF_GFX_MEMORY);

    return r;
}

static pool_t* pool_of(const void* a) {
    for (int i = 0; i < POOLS; i++)
        if (pools[i].first && (const uint8_t*)a >= pools[i].virt && (const uint8_t*)a < pools[i].virt + pools[i].size)
            return &pools[i];
    return 0;
}

void pgx_free(void* ptr) {
    pool_t* p = ptr ? pool_of(ptr) : 0;
    if (!p)
        return;

    pgx_mutex_lock(PGX_MUTEX_MALLOC);
    block* last = 0;
    for (block* b = p->first; b; last = b, b = b->next) {
        if ((uint8_t*)b + HEAD(p) != (uint8_t*)ptr)
            continue;

        b->used = 0;
        if (b->next && !b->next->used) {
            b->size += HEAD(p) + b->next->size;
            b->next = b->next->next;
        }

        if (last && !last->used) {
            last->size += HEAD(p) + b->size;
            last->next = b->next;
        }

        break;
    }

    pgx_mutex_unlock(PGX_MUTEX_MALLOC);
}

uintptr_t pgx_virt2phys(void* addr) {
    pool_t* p = pool_of(addr);
    return p ? p->phys + (uintptr_t)((uint8_t*)addr - p->virt) : (uintptr_t)addr;
}

void* pgx_phys2virt(uintptr_t addr) {
    for (int i = 0; i < POOLS; i++)
        if (pools[i].first && addr >= pools[i].phys && addr - pools[i].phys < pools[i].size)
            return pools[i].virt + (addr - pools[i].phys);
    return (void*)addr;
}
