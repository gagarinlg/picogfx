# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""Writes include/pgx_nema_names.h, the headers in compat/ and compat/nema_symbols.txt from the public headers.

    python tools/make_names.py

Every public name of picogfx gets a macro with the name it has in the vendor's interface. Names that exist only in picogfx
(pgx_ext.h and the list OWN) are left out."""
import os, re
ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
HEADERS = ['pgx.h', 'pgx_font.h', 'pgx_vg.h', 'pgx_raw.h', 'pgx_filter.h']
OWN = {'PGX_H', 'PGX_EQUALIZE_CALLS', 'PGX_RAW_H', 'PGX_FILTER_H', 'PGX_FONT_H', 'PGX_VG_H', 'PGX_NEMA_NAMES', 'PGX_BL_', 'PGX_VERSION_MAJOR', 'PGX_VERSION_MINOR',
       'PGX_VERSION_PATCH', 'PGX_AA_ALL', 'PGX_A1',
       # alternatives to functions of the original
       'pgx_enable_anchored_gradient', 'pgx_hide_triangles', 'pgx_interpolate_texture', 'pgx_mat4x4_perspective_rh', 'pgx_set_blend_complete',
       'pgx_string_indexed_size', 'pgx_stroke_rounded_rect_aa', 'pgx_vg_draw_path_perspective', 'pgx_vg_draw_ring_transformed', 'pgx_vg_masking_all', 'pgx_vg_grad_set_exact', 'pgx_vg_draw_tsvg_isolated',
       'pgx_vg_paint_set_grad_conical_exact', 'pgx_vg_set_exact_thin_lines', 'pgx_vg_set_exact_paths'}
SPECIAL = {'pgx_color_var_t': ['color_var_t'], 'pgx_free': ['tsi_free'], 'pgx_malloc': ['tsi_malloc'], 'pgx_malloc_pool': ['tsi_malloc_pool'],
           'pgx_malloc_init': ['tsi_malloc_init'], 'pgx_malloc_init_pool': ['tsi_malloc_init_pool'],
           'pgx_malloc_init_pool_aligned': ['tsi_malloc_init_pool_aligned'], 'pgx_virt2phys': ['tsi_virt2phys'], 'pgx_phys2virt': ['tsi_phys2virt'],
           'PGX_MUTEX_RB': ['MUTEX_RB'], 'PGX_MUTEX_MALLOC': ['MUTEX_MALLOC'], 'PGX_MUTEX_FLUSH': ['MUTEX_FLUSH'], 'PGX_MUTEX_MAX': ['MUTEX_MAX'],
           **{'PGX_' + n: [n] for n in ('CL_NOP', 'CL_PUSH', 'CL_RETURN', 'CL_ABORT', 'CL_BATCH_SHIFT', 'CL_BATCH_LOOP', 'CL_ALIGNMENT_MASK', 'SUBMISSION_ID_MASK')},
           'PGX_AA_E0': ['RAST_AA_E0'], 'PGX_AA_E1': ['RAST_AA_E1'], 'PGX_AA_E2': ['RAST_AA_E2'], 'PGX_AA_E3': ['RAST_AA_E3']}
SHIMS = {'nema_vg.h': 'pgx_vg.h', 'nema_vg_context.h': 'pgx_vg.h', 'nema_vg_path.h': 'pgx_vg.h', 'nema_vg_paint.h': 'pgx_vg.h',
         'nema_vg_font.h': 'pgx_vg.h', 'nema_vg_tsvg.h': 'pgx_vg.h', 'nema_font.h': 'pgx_font.h'}
SHIMS.update({'nema_%s.h' % n: 'pgx.h' for n in ('core', 'hal', 'sys_defs', 'cmdlist', 'graphics', 'raster', 'blender', 'math', 'matrix3x3', 'matrix4x4',
                                                'easing', 'interpolators', 'transitions', 'provisional', 'error', 'version')})
SHIMS.update({'tsi_malloc.h': 'pgx.h', 'build_version.h': 'pgx.h', 'nema_vg_version.h': 'pgx_vg.h'})
# tags of structures, for forward declarations, and what else programs may find in the headers
MORE = {'nema_buffer_t_': 'pgx_buffer_t_', 'nema_ringbuffer_t_': 'pgx_ringbuffer_t_', 'nema_cmdlist_t_': 'pgx_cmdlist_t_',
        '_img_obj_': 'pgx_img_obj_t_', 'img_obj_t': 'pgx_img_obj_t', '_color_var_t': 'pgx_color_var_t_'}
MARK = '/* SPDX-License-Identifier: MIT */\n/* Copyright (c) 2026 Malte Langermann */\n/* Written by tools/make_names.py. Do not edit. */\n'

def names():
    seen = []
    for h in HEADERS:
        p = os.path.join(ROOT, 'include', h)
        if not os.path.exists(p): continue
        text = re.sub(r'/\*.*?\*/', '', open(p, encoding='utf8').read(), flags=re.S)
        text = re.sub(r'#include.*', '', text)
        for n in re.findall(r'\b(?:pgx|PGX)_\w+', text):
            if n not in seen and n not in OWN and not re.search(r'_(t_|s|e)$', n): seen.append(n)
    return seen

def original(n):
    if n in SPECIAL: return SPECIAL[n]
    return [('nema_' if n[0] == 'p' else 'NEMA_') + n[4:]]

def put(path, text):
    with open(os.path.join(ROOT, path), 'w', encoding='utf8', newline='\n') as f: f.write(text)

if __name__ == '__main__':
    ns = names()
    s = MARK + '''/* The names of the vendor's interface for the functions, types and constants of picogfx. Active if PGX_NEMA_NAMES is defined, as
   it is in the headers of compat/. Do not include the vendor's headers in the same source file. */
#ifdef PGX_NEMA_NAMES
#ifndef PGX_NEMA_NAMES_H
#define PGX_NEMA_NAMES_H
'''
    for n in ns:
        for o in original(n): s += '#define %-40s %s\n' % (o, n)
    s += '#define %-40s %s\n' % ('NEMA_A1', 'PGX_BW1')
    for name, real in MORE.items(): s += '#define %-40s %s\n' % (name, real)
    s += '#ifndef FORCE_INLINE\n#define FORCE_INLINE\n#endif\n'
    s += '#ifndef TLS_VAR\n#ifdef PGX_THREAD_LOCAL\n#define TLS_VAR PGX_THREAD_LOCAL\n#else\n#define TLS_VAR\n#endif\n#endif\n'
    s += '#endif\n#endif\n'
    put('include/pgx_nema_names.h', s)
    for shim, real in SHIMS.items():
        put('compat/' + shim, MARK + '#ifndef PGX_NEMA_NAMES\n#define PGX_NEMA_NAMES\n#endif\n'
            '/* programs may rely on these two */\n#include <stdio.h>\n#include <stdlib.h>\n\n#include "%s"\n' % real)
    funcs = []
    for h in HEADERS:
        p = os.path.join(ROOT, 'include', h)
        if not os.path.exists(p): continue
        text = re.sub(r'/\*.*?\*/', '', open(p, encoding='utf8').read(), flags=re.S)
        text = re.sub(r'(?m)^[ \t]*#(?:.*\\\n)*.*$', '', text)
        text = re.sub(r'static inline[^;{]*\{[^}]*\}', '', text)
        funcs += [f for f in re.findall(r'\b(pgx_\w+) *\([^;{}]*\)\s*(?:PGX_OLD\([^)]*\))?\s*;', text) if f not in funcs and f not in OWN]
    put('compat/nema_symbols.txt', ''.join('%s %s\n' % (o, f) for f in funcs for o in original(f)))
    print(len(ns), 'names,', len(funcs), 'functions')
