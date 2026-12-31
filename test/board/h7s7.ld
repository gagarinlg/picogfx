/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
__stack = 0x20010000;
/* code in the AXI SRAM, where the GPU sees the pictures as well; stack in the DTCM */
MEMORY { CODE (rwx) : ORIGIN = 0x24000000, LENGTH = 160K
 DATA (rw) : ORIGIN = 0x24028000, LENGTH = 296K }
SECTIONS { .text : { KEEP(*(.vec)) *(.text*) *(.rodata*) *(.data*) . = ALIGN(4); } >CODE .ARM.exidx : { *(.ARM.exidx*) } >CODE
 .bss (NOLOAD) : { __bss_start__ = .; *(.bss*) *(COMMON) . = ALIGN(4); __bss_end__ = .; } >DATA }
