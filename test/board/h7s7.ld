/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
__stack = 0x20010000;
/* The pictures and the heap come first, so that programs can be compared: the time for a texture depends on where it lies in the memory. */
/* code in the AXI SRAM, where the GPU sees the pictures as well; stack in the DTCM */
MEMORY { ITCM (rwx) : ORIGIN = 0x00000400, LENGTH = 63K
 CODE (rwx) : ORIGIN = 0x24000000, LENGTH = 179K
 DATA (rw) : ORIGIN = 0x2402cc00, LENGTH = 277K
 DTCM (rw) : ORIGIN = 0x20000000, LENGTH = 32K }
/* the functions of the compiler's libraries, the test cases and functions that only start or have no counterpart in the original in the ITCM, as the AXI SRAM is almost full */
SECTIONS { .itcm : { *(.text.[abcefrtv]_*) *(.text.main) *(.text.raw_parts .text.raw_pixel .text.grey_parts .text.pgx_vg_set_mask_any_order .text.pgx_keep_state .text.pgx_clip_push .text.pgx_clip_pop .text.pgx_stroke_rounded_rect_aa .text.pgx_string_indexed_size .text.pgx_i_usable .text.pgx_i_foreign_blend .text.raster_font .text.curve_in_perspective) *(.text.show_*) *(.text.cut_* .text.window_sides* .text.outline .text.outline_pixels .text.slices .text.cube .text.second_join .text.stroke_closed_twice .text.frame_like_original .text.pgx_v_box_misses .text.corner_middle .text.fan_between .text.stroke_frame .text.keep_dashes .text.nothing_before .text.blur_pass .text.sort_mosaic .text.make_font .text.halve_cubic* .text.arc_without_length .text.beside .text.arc_extremes .text.pgx_vg_grad_set_accurate .text.pgx_cl_bind_sectored_circular) *(.text.pgx_cl_add_multiple* .text.pgx_cl_set_* .text.pgx_ext_hold_* .text.pgx_buffer_create* .text.pgx_ocd_* .text.all_counters* .text.pgx_cl_create* .text.pgx_cl_destroy .text.pgx_brk_* .text.pgx_ez_* .text.pgx_malloc_* .text.pgx_vg_init* .text.pgx_table_* .text.pgx_vg_*_exact .text.pgx_vg_*_isolated .text.pgx_vg_*_transformed .text.pgx_vg_*_perspective .text.pgx_blit_nine_patch .text.pgx_fill_rect_?gradient .text.pgx_init* .text.pgx_reinit .text.pgx_image_* .text.pgx_shadow_* .text.pgx_cl_check* .text.pgx_blit_mesh* .text.pgx_vg_generate*) *libm*.a:*(.text*) *libc*.a:*(.text*) *libg*.a:*(.text*) . = ALIGN(4); } >ITCM
 .text : { KEEP(*(.vec)) *(.text*) *(.rodata*) *(.data*) . = ALIGN(4); } >CODE .ARM.exidx : { *(.ARM.exidx*) } >CODE
 .bench (NOLOAD) : { *(.bss.bench) } >DTCM
 .bss (NOLOAD) : { __bss_start__ = .; *(.bss.test_mem) *(.bss.heap) *(.bss*) *(COMMON) . = ALIGN(4); __bss_end__ = .; } >DATA }
