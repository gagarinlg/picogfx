/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* Memory and register access for the test programs that run in a CPU emulator. Compiled for the library under test and,
   for comparison, for the vendor library; the names are those of the original interface. */
#include "nema_core.h"
#include "test.h"
#define GPU ((volatile uint32_t*)0x52014000)
static uint8_t heap[6 << 20] __attribute__((aligned(64)));
static uint32_t top;
static nema_ringbuffer_t rb;
nema_cmdlist_t CL;

static void* take(int n) {
    if (n < 0)
        return 0;

    void* p = heap + top;
    top = (top + (uint32_t)n + 63) & ~63u;
    return top > sizeof heap ? 0 : p;
}

int32_t nema_sys_init(void) {
    rb.bo = nema_buffer_create(4096);
    return nema_rb_init(&rb, 1);
}

int nema_wait_irq(void) {
    return 0;
}

int nema_wait_irq_cl(int id) {
    (void)id;
    return 0;
}

int nema_wait_irq_brk(int id) {
    (void)id;
    return 0;
}

uint32_t nema_reg_read(uint32_t r) {
    return GPU[r / 4];
}

void nema_reg_write(uint32_t r, uint32_t v) {
    GPU[r / 4] = v;
}

nema_buffer_t nema_buffer_create(int n) {
    nema_buffer_t b;
    b.size = n;
    b.fd = 0;
    b.base_virt = take(n);
    b.base_phys = (uintptr_t)b.base_virt;
    return b;
}

nema_buffer_t nema_buffer_create_pool(int p, int n) {
    (void)p;
    return nema_buffer_create(n);
}

void* nema_buffer_map(nema_buffer_t* b) {
    return b->base_virt;
}

void nema_buffer_unmap(nema_buffer_t* b) {
    (void)b;
}

void nema_buffer_destroy(nema_buffer_t* b) {
    b->base_virt = 0;
}

uintptr_t nema_buffer_phys(nema_buffer_t* b) {
    return b->base_phys;
}

void nema_buffer_flush(nema_buffer_t* b) {
    (void)b;
}

void* nema_host_malloc(size_t n) {
    return take((int)n);
}

void nema_host_free(void* p) {
    (void)p;
}

int nema_mutex_lock(int i) {
    (void)i;
    return 0;
}

int nema_mutex_unlock(int i) {
    (void)i;
    return 0;
}

void platform_disable_cache(void) {
}

void platform_invalidate_cache(void) {
}

int t_init(void) {
    int r = nema_init();
    CL = nema_cl_create_sized(1 << 20);
    return r;
}

#define NO_OPERATION 0x010000U
static int padding;

/* 0: one large list, 1: one that grows, 2: circular with small sectors. pad: commands without effect at the beginning,
   which move the places where the list is continued. */
void t_list(int kind, int pad) {
    nema_cl_unbind();
    padding = pad;
    if (kind == 1)
        CL = nema_cl_create();
    else
        CL = nema_cl_create_sized(kind >= 2 ? 4096 : 1 << 20);
    if (kind >= 2) /* 3: the smallest sectors, 64 words */
        nema_cl_bind_sectored_circular(&CL, kind == 2 ? 4 : 16);
}

void t_run(int i) {
    nema_cl_rewind(&CL);
    nema_cl_bind(&CL);
    for (int k = 0; k < padding; k++)
        nema_cl_add_cmd(NO_OPERATION, 0);
    test_reset();
    test_cases[i].run();
    nema_cl_submit(&CL);
}

int main(void) {
    return 0;
}
