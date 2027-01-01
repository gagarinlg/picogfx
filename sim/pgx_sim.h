/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* Software model of the GPU for tests on a PC. */
#ifndef PGX_SIM_H
#define PGX_SIM_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum pgx_sim_chip_e { PGX_SIM_H7S7 = 0, PGX_SIM_U5G9 = 1 };
/* translate a GPU address; return 0 if the range is not valid */
typedef uint8_t *(*pgx_sim_mem_fn)(uint32_t address, uint32_t bytes);
typedef struct pgx_sim_stats_s {
    uint32_t errors;                /* things that would hang the core, write outside of the target or read junk */
    uint32_t hang;                  /* the real core would stand still now */
    uint32_t jobs, irqs, draws, commands, writes;
    uint64_t list_words, pixels, words, texels, written;
    char     text[1200];            /* the first messages */
} pgx_sim_stats;
void     pgx_sim_reset(int chip, pgx_sim_mem_fn memory);
void     pgx_sim_write(uint32_t reg, uint32_t value);   /* what the CPU does: also starts jobs through the ring */
uint32_t pgx_sim_read(uint32_t reg);
void     pgx_sim_run(uint32_t address, uint32_t words); /* run one command list without the ring */
pgx_sim_stats *pgx_sim_get_stats(void);
#ifdef __cplusplus
}
#endif
#endif
