/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* Written by tools/make_filters.py, which also explains what the programs do. Do not edit. */
#ifndef PGX_FILTER_CODE_H
#define PGX_FILTER_CODE_H

static const pgx_word code_yuv_xy2[5] = {
    { 0x000c10ebu, 0x00000000u },  /* r0 = tex1[r1]; step xy/2 */
    { 0x100c1109u, 0x00000000u },  /* r2 = tex2[r1] */
    { 0x180c1189u, 0x0000800cu },  /* r3 = tex3[r1]; r0 = r2 + r0 */
    { 0x000c0000u, 0x0000c00cu },  /* r0 = r3 + r0 */
    { 0x000c0002u, 0x90000010u },  /* o = yuv(r0); out */
};
#define START_yuv_xy2 (CODE(0))

static const pgx_word code_yuv_x2[5] = {
    { 0x000c10fbu, 0x00000000u },  /* r0 = tex1[r1]; step x/2 */
    { 0x100c1109u, 0x00000000u },  /* r2 = tex2[r1] */
    { 0x180c1189u, 0x0000800cu },  /* r3 = tex3[r1]; r0 = r2 + r0 */
    { 0x000c0000u, 0x0000c00cu },  /* r0 = r3 + r0 */
    { 0x000c0002u, 0x90000010u },  /* o = yuv(r0); out */
};
#define START_yuv_x2 (CODE(0))

static const pgx_word code_yuv_same[4] = {
    { 0x100c1109u, 0x00000000u },  /* r2 = tex2[r1] */
    { 0x180c1189u, 0x0000800cu },  /* r3 = tex3[r1]; r0 = r2 + r0 */
    { 0x000c0000u, 0x0000c00cu },  /* r0 = r3 + r0 */
    { 0x000c0002u, 0x90000010u },  /* o = yuv(r0); out */
};
#define START_yuv_same (CODE_PRELOAD(1, 0, 0) | CODE(0))

static const pgx_word code_yuv_pairs[5] = {
    { 0x000c10ebu, 0x00000000u },  /* r0 = tex1[r1]; step xy/2 */
    { 0x180c1109u, 0x00000000u },  /* r3 = tex2[r1] */
    { 0x000c0c00u, 0x0001c008u },  /* r0.r = r3.a */
    { 0x000c0a00u, 0x0000c008u },  /* r0.g = r3 */
    { 0x000c0002u, 0x90000010u },  /* o = yuv(r0); out */
};
#define START_yuv_pairs (CODE(0))

static const pgx_word code_yuv_packed[1] = {
    { 0x000c0002u, 0x90000010u },  /* o = yuv(r0); out */
};
#define START_yuv_packed (CODE_PRELOAD(1, 0, 0) | CODE(0))

static const pgx_word code_taps3[4] = {
    { 0x100c109bu, 0x00000000u },  /* r2 = tex1[r1]; step +x */
    { 0x100c109bu, 0x03046404u },  /* r2 = tex1[r1]; step +x; r3 = r2*C1 + C0 */
    { 0x100c1089u, 0x0f049c45u },  /* r2 = tex1[r1]; r3 = r2*C2 + r3; r3.a = r2.a */
    { 0x000c0002u, 0x801cdc04u },  /* o = r2*C3 + r3; o.a = r3.a; out */
};
#define START_taps3 (CODE(0))

static const pgx_word code_edge[4] = {
    { 0x100c109bu, 0x00000000u },  /* r2 = tex1[r1]; step +x */
    { 0x100c109bu, 0x03046404u },  /* r2 = tex1[r1]; step +x; r3 = r2*C1 + C0 */
    { 0x100c1089u, 0x0c000041u },  /* r2 = tex1[r1]; r3.a = r2.a */
    { 0x000c0002u, 0x801c5c14u },  /* o = r2*C1 - r3; o.a = r3.a; out */
};
#define START_edge (CODE(0))

static const pgx_word code_mean[10] = {
    { 0x100c109bu, 0x00000000u },  /* r2 = tex1[r1]; step +x */
    { 0x100c10abu, 0x03046404u },  /* r2 = tex1[r1]; step +y; r3 = r2*C1 + C0 */
    { 0x100c10bbu, 0x03045c04u },  /* r2 = tex1[r1]; step -x; r3 = r2*C1 + r3 */
    { 0x100c10bbu, 0x03049c04u },  /* r2 = tex1[r1]; step -x; r3 = r2*C2 + r3 */
    { 0x100c10cbu, 0x03049c04u },  /* r2 = tex1[r1]; step -y; r3 = r2*C2 + r3 */
    { 0x100c10cbu, 0x03049c04u },  /* r2 = tex1[r1]; step -y; r3 = r2*C2 + r3 */
    { 0x100c109bu, 0x03045c04u },  /* r2 = tex1[r1]; step +x; r3 = r2*C1 + r3 */
    { 0x100c109bu, 0x03049c04u },  /* r2 = tex1[r1]; step +x; r3 = r2*C2 + r3 */
    { 0x100c1089u, 0x03049c04u },  /* r2 = tex1[r1]; r3 = r2*C2 + r3 */
    { 0x000c0002u, 0x80149c04u },  /* o = r2*C2 + r3; o.a = r2.a; out */
};
#define START_mean (CODE(0))

static const pgx_word code_gauss[10] = {
    { 0x100c109bu, 0x00000000u },  /* r2 = tex1[r1]; step +x */
    { 0x100c10abu, 0x0304e404u },  /* r2 = tex1[r1]; step +y; r3 = r2*C3 + C0 */
    { 0x100c10bbu, 0x03049c04u },  /* r2 = tex1[r1]; step -x; r3 = r2*C2 + r3 */
    { 0x100c10bbu, 0x03045c04u },  /* r2 = tex1[r1]; step -x; r3 = r2*C1 + r3 */
    { 0x100c10cbu, 0x03049c04u },  /* r2 = tex1[r1]; step -y; r3 = r2*C2 + r3 */
    { 0x100c10cbu, 0x03045c04u },  /* r2 = tex1[r1]; step -y; r3 = r2*C1 + r3 */
    { 0x100c109bu, 0x03049c04u },  /* r2 = tex1[r1]; step +x; r3 = r2*C2 + r3 */
    { 0x100c109bu, 0x03045c04u },  /* r2 = tex1[r1]; step +x; r3 = r2*C1 + r3 */
    { 0x100c1089u, 0x03049c04u },  /* r2 = tex1[r1]; r3 = r2*C2 + r3 */
    { 0x000c0002u, 0x80145c04u },  /* o = r2*C1 + r3; o.a = r2.a; out */
};
#define START_gauss (CODE(0))

static const pgx_word code_sharpen[15] = {
    { 0x100c109bu, 0x0304e004u },  /* r2 = tex1[r1]; step +x; r3 = r0*C3 + C0 */
    { 0x100c10abu, 0x00000000u },  /* r2 = tex1[r1]; step +y */
    { 0x100c10bbu, 0x03049c04u },  /* r2 = tex1[r1]; step -x; r3 = r2*C2 + r3 */
    { 0x100c10bbu, 0x03045c04u },  /* r2 = tex1[r1]; step -x; r3 = r2*C1 + r3 */
    { 0x100c10cbu, 0x03049c04u },  /* r2 = tex1[r1]; step -y; r3 = r2*C2 + r3 */
    { 0x100c10cbu, 0x03045c04u },  /* r2 = tex1[r1]; step -y; r3 = r2*C1 + r3 */
    { 0x100c109bu, 0x03049c04u },  /* r2 = tex1[r1]; step +x; r3 = r2*C2 + r3 */
    { 0x100c109bu, 0x03045c04u },  /* r2 = tex1[r1]; step +x; r3 = r2*C1 + r3 */
    { 0x100c1089u, 0x03049c04u },  /* r2 = tex1[r1]; r3 = r2*C2 + r3 */
    { 0x000c0000u, 0x03045c04u },  /* r3 = r2*C1 + r3 */
    { 0x000c0000u, 0x02075814u },  /* r2 = r0*1 - r3 */
    { 0x000c0000u, 0x03074614u },  /* r3 = r3*1 - r0 */
    { 0x000c0000u, 0x00050404u },  /* r0 = r2*C0.a + r0 */
    { 0x000c0000u, 0x03052604u },  /* r3 = r3*C0.a + C0 */
    { 0x000c0002u, 0x80075814u },  /* o = r0*1 - r3; o.a = r0.a; out */
};
#define START_sharpen (CODE_PRELOAD(1, 0, 0) | CODE(0))

static const pgx_word code_mosaic[10] = {
    { 0x100c109bu, 0x00000000u },  /* r2 = tex1[r1]; step +x */
    { 0x100c10abu, 0x00000000u },  /* r2 = tex1[r1]; step +y */
    { 0x100c10bbu, 0x00048404u },  /* r2 = tex1[r1]; step -x; r0 = r2*C2 + r0 */
    { 0x100c10bbu, 0x00044404u },  /* r2 = tex1[r1]; step -x; r0 = r2*C1 + r0 */
    { 0x100c10cbu, 0x00048404u },  /* r2 = tex1[r1]; step -y; r0 = r2*C2 + r0 */
    { 0x100c10cbu, 0x00044404u },  /* r2 = tex1[r1]; step -y; r0 = r2*C1 + r0 */
    { 0x100c109bu, 0x00048404u },  /* r2 = tex1[r1]; step +x; r0 = r2*C2 + r0 */
    { 0x100c109bu, 0x00044404u },  /* r2 = tex1[r1]; step +x; r0 = r2*C1 + r0 */
    { 0x100c1089u, 0x00048404u },  /* r2 = tex1[r1]; r0 = r2*C2 + r0 */
    { 0x000c0002u, 0x80044404u },  /* o = r2*C1 + r0; o.a = r0.a; out */
};
#define START_mosaic (CODE_PRELOAD(1, 0, 0) | CODE(0))

static const pgx_word code_median3_x[6] = {
    { 0x100c109bu, 0x00000000u },  /* r2 = tex1[r1]; step +x */
    { 0x100c109bu, 0x00000000u },  /* r2 = tex1[r1]; step +x */
    { 0x000c0000u, 0x0f008059u },  /* r3 = max(r2, r0); r3.a = r2.a */
    { 0x100c1089u, 0x0000801cu },  /* r0 = min(r2, r0); r2 = tex1[r1] */
    { 0x000c0000u, 0x0300981cu },  /* r3 = min(r2, r3) */
    { 0x000c0002u, 0x8018c018u },  /* o = max(r3, r0); o.a = r3.a; out */
};
#define START_median3_x (CODE_PRELOAD(1, 0, 0) | CODE(0))

static const pgx_word code_median3_y[6] = {
    { 0x100c10abu, 0x00000000u },  /* r2 = tex1[r1]; step +y */
    { 0x100c10abu, 0x00000000u },  /* r2 = tex1[r1]; step +y */
    { 0x000c0000u, 0x0f008059u },  /* r3 = max(r2, r0); r3.a = r2.a */
    { 0x100c1089u, 0x0000801cu },  /* r0 = min(r2, r0); r2 = tex1[r1] */
    { 0x000c0000u, 0x0300981cu },  /* r3 = min(r2, r3) */
    { 0x000c0002u, 0x8018c018u },  /* o = max(r3, r0); o.a = r3.a; out */
};
#define START_median3_y (CODE_PRELOAD(1, 0, 0) | CODE(0))

static const pgx_word code_warp[2] = {
    { 0x000c1089u, 0x00000000u },  /* r0 = tex1[r1] */
    { 0x000c0002u, 0x80000008u },  /* o = r0; o.a = r0.a; out */
};
#define START_warp (CODE_PRELOAD(2, 0, 1) | CODE(0))

static const pgx_word code_threshold[1] = {
    { 0x003a0002u, 0x8004800cu },  /* o = C2 + r0; o.a = r0.a; out; keep C1 <= r0 */
};
#define START_threshold (CODE_PRELOAD(1, 0, 0) | CODE(0))

static const pgx_word code_contrast[6] = {
    { 0x000c0000u, 0x03076c14u },  /* r3 = r2*1 - C1 */
    { 0x000c0000u, 0x0200d80cu },  /* r2 = r3 + r3 */
    { 0x000c0000u, 0x0200900cu },  /* r2 = r2 + r2 */
    { 0x000c0000u, 0x0200980cu },  /* r2 = r2 + r3 */
    { 0x000c0002u, 0x80149e04u },  /* o = r3*C2 + r3; o.a = r2.a; out; last */
    { 0x000c0002u, 0x80149404u },  /* o = r2*C2 + r2; o.a = r2.a; out */
};
#define START_contrast (CODE_PRELOAD(1, 0, 2) | CODE(0))

static const pgx_word code_matrix[5] = {
    { 0x000c0000u, 0x02046604u },  /* r2 = r3*C1 + C0 */
    { 0x000c0000u, 0x0306c008u },  /* r3 = r3.gbr */
    { 0x000c0000u, 0x02049604u },  /* r2 = r3*C2 + r2 */
    { 0x000c0000u, 0x0306c008u },  /* r3 = r3.gbr */
    { 0x000c0002u, 0x801cd604u },  /* o = r3*C3 + r2; o.a = r3.a; out */
};
#define START_matrix (CODE_PRELOAD(1, 0, 3) | CODE(0))

static const pgx_word code_to_ycbcr[9] = {
    { 0x000c0000u, 0x01002604u },  /* r1 = r3*r0 + C0 */
    { 0x000c0000u, 0x02074814u },  /* r2 = r0*1 - r1 */
    { 0x000c0000u, 0x02045604u },  /* r2 = r3*C1 + r2 */
    { 0x000c0000u, 0x03070008u },  /* r3 = r3.brg */
    { 0x000c0000u, 0x0204d604u },  /* r2 = r3*C3 + r2 */
    { 0x000c0000u, 0x01002604u },  /* r1 = r3*r0 + C0 */
    { 0x000c0000u, 0x02074c14u },  /* r2 = r2*1 - r1 */
    { 0x000c0000u, 0x03070008u },  /* r3 = r3.brg */
    { 0x000c0002u, 0x801c9604u },  /* o = r3*C2 + r2; o.a = r3.a; out */
};
#define START_to_ycbcr (CODE_PRELOAD(1, 0, 3) | CODE(0))

static const pgx_word code_from_ycbcr[7] = {
    { 0x000c0000u, 0x0206c008u },  /* r2 = r3.gbr */
    { 0x000c0000u, 0x05046465u },  /* r1 = r2*C1 + C0; r1.a = r3.a */
    { 0x000c0000u, 0x0204bc04u },  /* r2 = r2*C2 + C3 */
    { 0x000c0000u, 0x11000210u },  /* r1 = yuv(r1) */
    { 0x000c0000u, 0x12000410u },  /* r2 = yuv(r2) */
    { 0x000c0a00u, 0x01008008u },  /* r1.g = r2 */
    { 0x000c0002u, 0x90318380u },  /* o = swap(r1, bgra); out */
};
#define START_from_ycbcr (CODE_PRELOAD(1, 0, 3) | CODE(0))

static const pgx_word code_table[9] = {
    { 0x000c0000u, 0x01060008u },  /* r1 = r3.rrr */
    { 0x000c0000u, 0x11040209u },  /* r1 = r1 & C0 */
    { 0x000c1109u, 0x01064008u },  /* r0 = tex2[r1]; r1 = r3.ggg */
    { 0x000c0000u, 0x11040209u },  /* r1 = r1 & C0 */
    { 0x000c1109u, 0x02045004u },  /* r0 = tex2[r1]; r2 = r0*C1 + r2 */
    { 0x000c0000u, 0x01068008u },  /* r1 = r3.bbb */
    { 0x000c0000u, 0x11040209u },  /* r1 = r1 & C0 */
    { 0x000c1109u, 0x02049004u },  /* r0 = tex2[r1]; r2 = r0*C2 + r2 */
    { 0x000c0002u, 0x801cd004u },  /* o = r0*C3 + r2; o.a = r3.a; out */
};
#define START_table (CODE_PRELOAD(1, 0, 3) | CODE(0))

static const pgx_word code_join[3] = {
    { 0x100c1189u, 0x00046004u },  /* r0 = r0*C1 + C0; r2 = tex3[r1] */
    { 0x180c1089u, 0x0004c404u },  /* r0 = r2*C3 + r0; r3 = tex1[r1] */
    { 0x000c0102u, 0x80048604u },  /* o = r3*C2 + r0; o.a = r0.a; out2 */
};
#define START_join (CODE_PRELOAD(0, 0, 0) | CODE(0))

static const pgx_word code_split[3] = {
    { 0x000c0082u, 0x00060008u },  /* o = r3.rrr; o.a = r0.a; out1; go */
    { 0x000c0102u, 0x00064008u },  /* o = r3.ggg; o.a = r0.a; out2; go */
    { 0x000c0182u, 0x80068008u },  /* o = r3.bbb; o.a = r0.a; out3 */
};
#define START_split (CODE_PRELOAD(0, 0, 3) | CODE(0))

static const pgx_word code_mosaic_1[1] = {
    { 0x000c100au, 0x801c6604u },  /* o = r3*C1 + C0; o.a = r3.a; out[r1] */
};
#define START_mosaic_1 (CODE_PRELOAD(3, 0, 3) | CODE(0))

static const pgx_word code_mosaic_2[1] = {
    { 0x000c100au, 0x801ca604u },  /* o = r3*C2 + C0; o.a = r3.a; out[r1] */
};
#define START_mosaic_2 (CODE_PRELOAD(3, 0, 3) | CODE(0))

static const pgx_word code_mosaic_3[1] = {
    { 0x000c100au, 0x801ce604u },  /* o = r3*C3 + C0; o.a = r3.a; out[r1] */
};
#define START_mosaic_3 (CODE_PRELOAD(3, 0, 3) | CODE(0))

static const pgx_word code_old_equalize[3] = {
    { 0x000c0000u, 0x11044609u },  /* r1 = r3 & C1 */
    { 0x000c1109u, 0x00000000u },  /* r0 = tex2[r1] */
    { 0x000c0002u, 0x80180008u },  /* o = r0; o.a = r3.a; out */
};
#define START_old_equalize (CODE_PRELOAD(1, 0, 3) | CODE(0))

static const pgx_word code_old_from_ycbcr[13] = {
    { 0x000c0000u, 0x0e076935u },  /* r2 = r0*1 - C1; r3.a = r0.g */
    { 0x000c0000u, 0x09048149u },  /* r1 = C2; r2.a = r0.r */
    { 0x000c0000u, 0x0304d404u },  /* r3 = r2*C3 + r2 */
    { 0x000c0000u, 0x03070008u },  /* r3 = r3.brg */
    { 0x000c0000u, 0x0201980cu },  /* r2 = r2.a + r3 */
    { 0x000c0000u, 0x01074214u },  /* r1 = r1*1 - r0 */
    { 0x000c0000u, 0x0304ca04u },  /* r3 = r1*C3 + r1 */
    { 0x000c0000u, 0x03070008u },  /* r3 = r3.brg */
    { 0x000c0000u, 0x02075c14u },  /* r2 = r2*1 - r3 */
    { 0x000c0000u, 0x0101c008u },  /* r1 = r3.a */
    { 0x000c0000u, 0x03078008u },  /* r3 = 0 */
    { 0x000c0000u, 0x01041a04u },  /* r1 = r1*C0 + r3 */
    { 0x000c0002u, 0x80074c14u },  /* o = r2*1 - r1; o.a = r0.a; out */
};
#define START_old_from_ycbcr (CODE_PRELOAD(1, 1, 0) | CODE(0))

static const pgx_word code_old_median[8] = {
    { 0x100c109bu, 0x00000000u },  /* r2 = tex1[r1]; step +x */
    { 0x000c0000u, 0x03008018u },  /* r3 = max(r2, r0) */
    { 0x100c10dbu, 0x0000801cu },  /* r0 = min(r2, r0); r2 = tex1[r1]; step y/2 */
    { 0x000c0000u, 0x02008018u },  /* r2 = max(r2, r0) */
    { 0x000c0000u, 0x0000981cu },  /* r0 = min(r2, r3) */
    { 0x100c10cbu, 0x03009818u },  /* r3 = max(r2, r3); r2 = tex1[r1]; step -y */
    { 0x000c0000u, 0x0300981cu },  /* r3 = min(r2, r3) */
    { 0x000c100au, 0x8010c018u },  /* o = max(r3, r0); o.a = r2.a; out[r1] */
};
#define START_old_median (CODE_PRELOAD(1, 1, 0) | CODE(0))

static const pgx_word code_old_sharpen[17] = {
    { 0x000c10bbu, 0x00000000u },  /* r0 = tex1[r1]; step -x */
    { 0x000c0000u, 0x03075014u },  /* r3 = r0*1 - r2 */
    { 0x000c0000u, 0x02074414u },  /* r2 = r2*1 - r0 */
    { 0x000c0000u, 0x0300c00cu },  /* r3 = r3 + r0 */
    { 0x100c1089u, 0x03075614u },  /* r3 = r3*1 - r2; r2 = tex1[r1] */
    { 0x000c0000u, 0x02075014u },  /* r2 = r0*1 - r2 */
    { 0x100c109bu, 0x0300980cu },  /* r3 = r2 + r3; r2 = tex1[r1]; step +x */
    { 0x000c0000u, 0x02074414u },  /* r2 = r2*1 - r0 */
    { 0x100c1089u, 0x03075614u },  /* r3 = r3*1 - r2; r2 = tex1[r1] */
    { 0x000c0000u, 0x02075014u },  /* r2 = r0*1 - r2 */
    { 0x100c10dbu, 0x0300980cu },  /* r3 = r2 + r3; r2 = tex1[r1]; step y/2 */
    { 0x000c0000u, 0x02074414u },  /* r2 = r2*1 - r0 */
    { 0x100c1089u, 0x03075614u },  /* r3 = r3*1 - r2; r2 = tex1[r1] */
    { 0x000c0000u, 0x02075014u },  /* r2 = r0*1 - r2 */
    { 0x100c10cbu, 0x0300980cu },  /* r3 = r2 + r3; r2 = tex1[r1]; step -y */
    { 0x000c0000u, 0x02074414u },  /* r2 = r2*1 - r0 */
    { 0x000c100au, 0x80075614u },  /* o = r3*1 - r2; o.a = r0.a; out[r1] */
};
#define START_old_sharpen (CODE_PRELOAD(1, 1, 2) | CODE(0))

static const pgx_word code_old_sharpen_16[1] = {
    { 0x000c100au, 0x80008008u },  /* o = r2; o.a = r0.a; out[r1] */
};
#define START_old_sharpen_16 (CODE_PRELOAD(1, 1, 2) | CODE(0))

static const pgx_word code_old_mosaic[6] = {
    { 0x000c109bu, 0x00000000u },  /* r0 = tex1[r1]; step +x */
    { 0x100c109bu, 0x00000000u },  /* r2 = tex1[r1]; step +x */
    { 0x180c10bbu, 0x00045045u },  /* r3 = tex1[r1]; step -x; r0 = r0*C1 + r2; r0.a = r2.a */
    { 0x100c10dbu, 0x00044404u },  /* r2 = tex1[r1]; step y/2; r0 = r2*C1 + r0 */
    { 0x100c10cbu, 0x00044604u },  /* r2 = tex1[r1]; step -y; r0 = r3*C1 + r0 */
    { 0x000c100au, 0x80044404u },  /* o = r2*C1 + r0; o.a = r0.a; out[r1] */
};
#define START_old_mosaic (CODE(0))

static const pgx_word code_old_mosaic_16[1] = {
    { 0x000c100au, 0x80180008u },  /* o = r0; o.a = r3.a; out[r1] */
};
#define START_old_mosaic_16 (CODE(0))

static const pgx_word code_old_mosaic_all[10] = {
    { 0x100c109bu, 0x00000000u },  /* r2 = tex1[r1]; step +x */
    { 0x100c109bu, 0x00048404u },  /* r2 = tex1[r1]; step +x; r0 = r2*C2 + r0 */
    { 0x100c10abu, 0x00048404u },  /* r2 = tex1[r1]; step +y; r0 = r2*C2 + r0 */
    { 0x100c10abu, 0x00048404u },  /* r2 = tex1[r1]; step +y; r0 = r2*C2 + r0 */
    { 0x100c10bbu, 0x00048404u },  /* r2 = tex1[r1]; step -x; r0 = r2*C2 + r0 */
    { 0x100c10bbu, 0x00048404u },  /* r2 = tex1[r1]; step -x; r0 = r2*C2 + r0 */
    { 0x100c10cbu, 0x00048404u },  /* r2 = tex1[r1]; step -y; r0 = r2*C2 + r0 */
    { 0x100c109bu, 0x00048404u },  /* r2 = tex1[r1]; step +x; r0 = r2*C2 + r0 */
    { 0x100c1089u, 0x00048404u },  /* r2 = tex1[r1]; r0 = r2*C2 + r0 */
    { 0x000c100au, 0x8010800cu },  /* o = r2 + r0; o.a = r2.a; out[r1] */
};
#define START_old_mosaic_all (CODE(0))

#endif
