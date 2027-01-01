/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* Functions of pgx_port_stm32.c beyond the platform interface in pgx.h. */
#ifndef PGX_PORT_H
#define PGX_PORT_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
/* The cache works with lines of 32 bytes. Memory that the GPU writes has to begin at a multiple of 32 and to be a
   multiple of 32 long; else the CPU may write back a neighbour and with it old pixels. */
void pgx_port_clean(const void* p, size_t n); /* CPU has written, GPU will read */
void pgx_port_invalidate(void* p, size_t n);  /* GPU has written, CPU will read. Also writes back first */
#ifdef __cplusplus
}
#endif
#endif
