/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* Test pictures on a board: started and asked for pictures by board.py through the debugger. Runs from RAM. */
#include "pgx.h"
#include "../test.h"
#ifndef NO_EXAMPLE /* too big for the internal memory of the STM32H7S7 */
#include "../../examples/hello.c"
#endif
#ifdef SHOW
#include "show.h"
#endif
#ifndef BENCH_SKIP
#define BENCH_SKIP 0
#endif
#ifndef LIST_BYTES
#define LIST_BYTES (1 << 18)
#endif
extern uint32_t __stack;
volatile uint32_t mbox[8]; /* request (number + 1), done, error, wait result, cycles of the GPU job */
pgx_cmdlist_t CL;
#define BENCH_MAX 400
uint32_t bench[BENCH_MAX]
              [4]; /* CPU cycles, cycles from submitting to the end, words of the list, cycles of submitting */
#define CYC (*(volatile uint32_t*)0xe0001004)
static void run(void);

static void fault(void) {
    mbox[2] = 0xdead;
    for (;;)
        __asm volatile("bkpt 1");
}

/* The processor starts here, still without instruction cache. */
__attribute__((section(".boot"), noinline)) void start(void) {
#if defined(PGX_PORT_STM32U5G9)
    /* 24 instead of 4 MHz */
    *(volatile uint32_t*)0x46020c08 = (*(volatile uint32_t*)0x46020c08 & 0x0fffffffu) | 1u << 28 | 1u << 23;
    *(volatile uint32_t*)0x40030400 = 5; /* ICACHE */
#elif defined(PGX_PORT_STM32H7S7)
#ifdef SHOW /* the firmware of the board was running: stop its DMA and its data cache */
    *(volatile uint32_t*)0x5c001054 |= 1u << 18; /* watchdog stands while the processor is halted */
    *(volatile uint32_t*)0x58004800 = 0xaaaa;
    *(volatile uint32_t*)0x5802447c |= 3u;      /* HPDMA, DMA2D */
    *(volatile uint32_t*)0x58024480 |= 1u << 4; /* GPDMA */
    __asm volatile("dsb");
    *(volatile uint32_t*)0x5802447c &= ~3u;
    *(volatile uint32_t*)0x58024480 &= ~(1u << 4);
    for (uint32_t set = 0; set < 256; set++)
        for (uint32_t way = 0; way < 4; way++)
            *(volatile uint32_t*)0xe000ef74 = way << 30 | set << 5;
    __asm volatile("dsb");
    *(volatile uint32_t*)0xe000ed14 &= ~(1u << 16);
    __asm volatile("dsb\n isb");
#endif
    *(volatile uint32_t*)0xe000ef50 = 0; /* empty and enable the instruction cache */
    __asm volatile("dsb\n isb");
    *(volatile uint32_t*)0xe000ed14 |= 1u << 17;
#endif
    __asm volatile("dsb\n isb");
    void (*volatile next)(void) = run;
    next();
}

static void run(void) {
    *(volatile uint32_t*)0xe000ed88 |= 0xfu << 20; /* FPU */
    __asm volatile("dsb\n isb");
    extern uint32_t __bss_start__, __bss_end__;
    for (uint32_t* p = &__bss_start__; p < &__bss_end__; p++)
        *p = 0;
    *(volatile uint32_t*)0xe000edfc |= 1u << 24;   /* cycle counter */
    *(volatile uint32_t*)0xe0001fb0 = 0xc5acce55u; /* Cortex-M7: unlock it */
    *(volatile uint32_t*)0xe0001000 |= 1;
    if (pgx_init()) {
        mbox[2] = 0x100 | pgx_get_error();
        for (;;)
            __asm volatile("bkpt 1");
    }

    CL = pgx_cl_create_sized(LIST_BYTES);
#ifdef SHOW
    show_init();
#endif
    mbox[1] = 0x1000;
    for (;;) {
        __asm volatile("bkpt 0"); /* back to board.py */
        uint32_t r = mbox[0];
#if defined(SHOW) && defined(PGX_PORT_STM32H7S7)
        *(volatile uint32_t*)0x58004800 = 0xaaaa; /* the watchdog of the firmware */
#endif
        if (!r)
            continue;
#ifndef NO_EXAMPLE
        if (r == 0x2000) {
            mbox[2] = hello_init() ? 0x200 : 0;
            hello_draw(30);
            (void)hello_frame();
        } else
#endif
            if (r == 0x3000) {
            memset(bench, 0, sizeof bench); /* not in the .bss on every board */
            for (int n = 0; n < 2 * BENCH_MAX; n++) {
                const int i = n % BENCH_MAX;
                if (!test_cases[i].name) {
                    n += BENCH_MAX - 1 - i;
                    continue;
                }

                const char* q = test_cases[i].name;
                if ((q[0] == 'e') != (n >= BENCH_MAX)) /* those keep memory, which the others would lack */
                    continue;
                /* not in the original, or crashes there */
                if (BENCH_SKIP && (q[0] == 'e' || (q[0] == 'v' && q[2] == 'r' && q[3] == 'a' && q[4] == 's')))
                    continue;

                for (int k = 0; k < 3; k++) {
                    pgx_cl_rewind(&CL);
                    pgx_cl_bind(&CL);
                    test_reset();
                    int o = CL.offset;
                    uint32_t a = CYC;
                    test_cases[i].run();
                    a = CYC - a;
                    int words = CL.offset - o;
                    uint32_t b = CYC;
                    pgx_cl_submit(&CL);
                    uint32_t c = CYC - b;
                    int e = pgx_cl_wait(&CL);
                    b = CYC - b;
                    if (!k || a < bench[i][0])
                        bench[i][0] = a;
                    if (!k || b < bench[i][1])
                        bench[i][1] = b;
                    if (!k || c < bench[i][3])
                        bench[i][3] = c;
                    bench[i][2] = e ? 0xffffffffu : (uint32_t)words;
                }
            }
        } else {
            uint32_t t;
            pgx_cl_rewind(&CL);
            pgx_cl_bind(&CL);
            test_reset();
            test_cases[r - 1].run();
            t = *(volatile uint32_t*)0xe0001004;
            pgx_cl_submit(&CL);
            mbox[3] = (uint32_t)pgx_cl_wait(&CL);
            mbox[4] = *(volatile uint32_t*)0xe0001004 - t;
            mbox[2] = pgx_get_error();
            if (mbox[3]) {
                pgx_reinit();
                CL.submission_id = -1;
            }
#ifdef SHOW
            show_picture(test_mem, test_cases[r - 1].name);
#endif
        }

        mbox[0] = 0;
        mbox[1] = r;
    }
}

__attribute__((section(".vec"), used))
const uint32_t vec[16] = {(uint32_t)&__stack, (uint32_t)start, [2 ... 15] = (uint32_t)fault};
