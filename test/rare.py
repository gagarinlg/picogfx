# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""Compares cases that programs rarely meet and no other test reaches: TSVG files under a global matrix, colour stops side by side,
buffers of the program for shapes with large coordinates, text that begins or ends with blanks, needles of triangles, qualities and ends of
lines that do not exist, more than one list that calls others.

    python test/rare.py ELF_PICOGFX ELF_VENDOR h7s7|u5g9 [FIRST COUNT [KIND ...]]

Arguments are random. Picture, results and error codes have to be the same."""
import random, sys
from unicorn import UcError
from compare import arguments
from direct import OUT, Direct
import fuzz_tsvg
from fuzz_tsvg import make
from make_tsvg import B, F, T, U, V, document
from special import MATRIX, SEGMENTS, TEXT, VALUES, number, start

def turned(R, far=60):
    """a matrix: none, moved, upright, turned"""
    k = R.randrange(4); s, t = (R.uniform(.4, 1.9) for _ in range(2)); a = R.uniform(-.7, .7)
    at = [number(R, -20, far), number(R, -20, far)]
    return [1, 0, 0, 0, 1, 0, 0, 0, 1] if k == 0 else [1, 0, at[0], 0, 1, at[1], 0, 0, 1] if k == 1 else [s, 0, at[0], 0, t, at[1], 0, 0, 1] if k == 2 else [s, a, at[0], -a, t, at[1], 0, 0, 1]

def files(p, R):
    """a file while a global matrix is set, which has to be there again afterwards"""
    p.m.u.mem_write(p.data + 0x3000, make(random.Random(R.getrandbits(30)), p.chip, R.random() < .3))
    p.call('vg_bind_font', (p.m.sym['vfont'],)); p.call('vg_stroke_set_dash_pattern', (0, 0)); p.put(MATRIX, '9f', *turned(R)); p.call('vg_set_global_matrix', (p.data + MATRIX,))
    p.call('vg_draw_tsvg', (p.data + 0x3000,))
    start(p, 1); p.call('vg_paint_set_opacity', (p.paint, 1.)); p.add('vg_draw_rect', 20., 30., 30., 10., 0, p.paint)
    p.call('vg_reset_global_matrix'); p.call('vg_stroke_set_dash_pattern', (0, 0))

def neighbours(p, R):
    """accurate gradients with stops that are 0 to 3 entries of the table apart"""
    size = R.choice([16, 64, 256, 1024]); n = R.randrange(2, 6); s = [0.]
    for _ in range(n - 2): s.append(min(1., s[-1] + R.choice([0, 1, 1, 2, 3, size // 3]) / size + R.choice([0, 0, 1e-4])))
    s.append(1.); c = [float(R.choice([0, 255, 90, 128])) for _ in range(4 * n)]
    start(p, 1); p.call('vg_paint_set_type', (p.paint, 1)); p.call('vg_set_grad_quality', (size, 1)); p.put(SEGMENTS, '%df' % (n + 2), *s, 1, 1); p.put(VALUES, '%df' % (4 * n + 8), *c, *c[-4:] * 2)
    p.call('vg_grad_set_accurate', (p.grad, n, p.data + SEGMENTS, p.data + VALUES)); x = R.choice([5., 400.])
    p.call('vg_paint_set_grad_linear', (p.paint, p.grad, 5., 5., x, 5., R.choice([0, 4, 12]))); p.add('vg_draw_rect', 4., 4., 120., 120., 0, p.paint)
    p.call('vg_set_grad_quality', (256, 0))

def buffers(p, R):
    """shapes with large coordinates, cut with the help of buffers of the program; after one that was too small, the original refuses all later ones"""
    alloc, tight = R.choice([0, 0, 1]), R.random() < .5; segs, floats = (R.randrange(1, 24), R.randrange(1, 60)) if tight else (512, 2048); once = tight and not alloc
    p.call('vg_handle_large_coords', (R.choice([1, 1, 1, 0]), alloc))
    if R.random() < .7: p.add('vg_bind_clip_coords_buffer', p.data + 0x6000, segs, p.data + 0x6400, floats)
    else:                                                           # the other function wants buffer objects
        p.put(0x5800, 'iiII', 512, 0, R.choice([p.data + 0x6000] * 5 + [0]), 0); p.put(0x5820, 'iiII', 2048, 0, R.choice([p.data + 0x6400] * 5 + [0]), 0)
        p.add('vg_bind_clip_coords_buf', p.data + 0x5800, R.choice([segs] * 5 + [0]), p.data + 0x5820, R.choice([4 * floats + R.randrange(4)] * 5 + [3]))
    start(p, R.choice([0, 1, 2]), R.choice([0xff40c0ff, 0x8040c0ff])); p.call('vg_stroke_set_width', (R.choice([.7, 4., 20.]),)); p.call('vg_set_quality', (0,))
    p.call('vg_stroke_set_join_style', (R.randrange(3),)); p.call('vg_stroke_set_cap_style', (R.randrange(3), R.randrange(3)))
    far = lambda: R.choice([number(R, 0, 128), number(R, 0, 128), number(R, -3000, 3000)]); n = R.randrange(2, 6)
    p.put(SEGMENTS, '%dB' % (n + 1), 1, *[2] * (n - 1), 0); p.put(VALUES, '%df' % (2 * n), *[far() for _ in range(2 * n)]); p.put(MATRIX, '9f', *turned(R))
    p.call('vg_path_set_shape', (p.path, n + 1, p.data + SEGMENTS, 2 * n, p.data + VALUES)); p.call('vg_path_set_matrix', (p.path, p.data + MATRIX)); more = R.random() < .5
    if not (once and more): p.add('vg_draw_path', p.path, p.paint)
    if more:
        p.put(SEGMENTS, '8B', 1, *R.choices([2, 5, 6, 10, 11, 0], k=6), 0); p.put(VALUES, '24f', *[far() for _ in range(24)])
        for i in range(2, 24, 5): p.put(VALUES + 4 * i, 'f', 2.)
        p.call('vg_path_set_shape', (p.path, 8, p.data + SEGMENTS, 24, p.data + VALUES)); p.add('vg_draw_path', p.path, p.paint); once |= p.result[-1] != 0
    if R.random() < .5: p.call('vg_unbind_clip_coords_buf')
    if not once: p.add('vg_draw_line', far(), far(), far(), far(), 0, p.paint)
    p.call('vg_unbind_clip_coords_buf'); p.call('vg_handle_large_coords', (0, 0)); p.call('vg_path_clear', (p.path,))

def blanks(p, R):
    text = ''.join(R.choice([' ', ' ', '  ', 'A', 'AB', 'B A', '\n', ' \n', 'ABBA']) for _ in range(R.randrange(1, 9))).encode() + b'\0'
    p.m.u.mem_write(p.data + TEXT, text); align = R.randrange(64); w, h = R.choice([0, 7, 20, 45, 120]), R.choice([0, 9, 60, 120])
    if R.random() < .5:
        p.m.call('make_font', R.choice([1, 2, 4, 8])); p.call('set_blend', (0x501, 0, 1, -1))
        p.add('print_to_position', p.data + TEXT, 4, 5, w, h, 0xff40c0ff, align, R.randrange(9), p.data + OUT, p.data + OUT + 4); p.call('print', (p.data + TEXT, 8, 60, w, h, 0xff40ff80, align))
        p.add('string_get_bbox', p.data + TEXT, p.data + OUT + 8, p.data + OUT + 12, w, align >> 4 & 1)
    else:
        start(p, R.randrange(3)); p.call('vg_stroke_set_width', (1.,)); p.call('vg_bind_font', (p.m.sym['vfont'],)); p.call('vg_set_font_size', (float(R.choice([8, 14, 30])),))
        p.put(MATRIX, '9f', *turned(R, 20)); p.call('vg_print', (p.paint, p.data + TEXT, 6., 6., float(w), float(h), align, p.data + MATRIX))

def needles(p, R):
    """smooth triangles and quads with sides of no or hardly any length"""
    a = [number(R, 10, 110), number(R, 10, 110)]; step = lambda: R.choice([0., 0., .0004, -.0004, .01, 1., -1., 30., -30.])
    b = [a[0] + step(), a[1] + step()]; c = [a[0] + step(), a[1] + step()]; d = [a[0] + step(), a[1] + step()]
    p.call('set_blend', (0x501, 0, -1, -1)); p.call('draw_triangle_aa', (*a, *b, *c, R.choice([0., .5, 3.]), 0xc040c0ff)); p.call('fill_triangle_aa' if 'pgx_fill_triangle_aa' in p.m.sym else 'fill_triangle_f', (*a, *b, *c, 0x8040ffff))
    p.call('draw_line_aa', (*a, *b, R.choice([0., .5, 3.]), 0xffffffff)); p.call('fill_quad_f', (*a, *b, *c, *d, 0x80ff4020))

def slivers(p, R):
    """triangles whose height is no more than a rounding error, drawn and with colours"""
    a = [number(R, 10, 110), number(R, 10, 110)]; b = [number(R, 10, 110), number(R, 10, 110)]; t = R.choice([.5, .25, 1.5, R.random()])
    c = [a[i] + t * (b[i] - a[i]) + R.choice([0., 2e-6, -2e-6, 8e-6, -8e-6, 3e-5, -3e-5, 1e-3]) for i in range(2)]; v = [a, b, c]; R.shuffle(v); v = sum(v, [])
    p.call('set_blend', (0x501, 0, -1, -1)); p.call('draw_triangle_aa', (*v, R.choice([.5, 3.]), 0xc040c0ff)); p.call('fill_triangle_f', (*v, 0xc0ffff40))
    p.put(0x3100, '12f', *[float(R.randrange(256)) for _ in range(12)]); p.call('enable_gradient', (1,)); p.call('interpolate_tri_colors', (*v, *(p.data + 0x3100 + 16 * i for i in range(3))))
    p.call('raster_rect', (5, 7, 40, 30)); p.call('enable_gradient', (0,))

def compressed(p, R):
    """a compressed target sets the order of the pixels, which lasts until the next target"""
    for form in R.sample([1, 18, 22, 23, 76, 77, 11], 3): p.call('bind_dst_tex', (p.target, 128, 128, form, 512)); p.add('texture_size', form, 0, 128, 128)
    p.call('bind_dst_tex', (p.target, 128, 128, 1, 512)); R.choice([unknown, indexed, arcs, files, blanks])(p, R)
    start(p, R.randrange(3), R.choice([0xff40c0ff, 0x8040c0ff])); p.call('vg_stroke_set_width', (R.choice([.6, 1., 5.]),)); p.call('vg_set_quality', (R.choice([0, 0, 1, 2, 4]),)); x, y = number(R, 30, 90), number(R, 30, 90)
    p.put(MATRIX, '9f', *turned(R)); m = R.choice([0, p.data + MATRIX]); kind = R.choice(['circle', 'ellipse', 'rounded_rect', 'rect', 'line', 'ring'])
    if p.chip == 'h7s7' and kind in ('ellipse', 'rounded_rect', 'circle'): p.call('vg_set_fill_rule', (R.randrange(2),))
    if kind == 'ring': p.add('vg_draw_ring', x, y, 25., 10., number(R, 20, 370), p.paint)
    else: p.add('vg_draw_' + kind, *{'circle': (x, y, 25.), 'ellipse': (x, y, 30., 12.), 'rounded_rect': (x, y, 40., 30., 8., 6.), 'rect': (x, y, 40., 20.), 'line': (x, y, 20., 99.)}[kind], m, p.paint)
    p.call('vg_set_quality', (0,))

def unknown(p, R):
    """qualities, ends and corners that do not exist"""
    start(p, R.choice([0, 0, 1, 2]), 0xff40c0ff); p.call('vg_set_quality', (R.randrange(16),)); p.call('vg_stroke_set_width', (R.choice([.7, 9.]),))
    p.call('vg_stroke_set_cap_style', (R.randrange(5), R.randrange(5))); p.call('vg_stroke_set_join_style', (R.randrange(5),)); n = R.randrange(2, 5)
    p.put(SEGMENTS, '%dB' % (n + 1), 1, *[2] * (n - 1), 0); p.put(VALUES, '%df' % (2 * n), *[number(R, 10, 118) for _ in range(2 * n)])
    p.call('vg_path_set_shape', (p.path, n + R.randrange(2), p.data + SEGMENTS, 2 * n, p.data + VALUES))
    if R.random() < .4: p.put(0x3800, '2f', 9, 5); p.call('vg_stroke_set_dash_pattern', (p.data + 0x3800, 2))
    p.add('vg_draw_path', p.path, p.paint); p.add('vg_draw_line', 20., 20., 90., 100., 0, p.paint)
    p.add('vg_draw_ring_generic', 60., 60., 30., 20., 200., p.paint, R.randrange(4), R.randrange(4))
    p.call('vg_stroke_set_dash_pattern', (0, 0)); p.call('vg_set_quality', (0,)); p.call('vg_stroke_set_cap_style', (0, 0)); p.call('vg_stroke_set_join_style', (0,)); p.call('vg_path_clear', (p.path,)); p.call('enable_tiling', (0,))

def calls(p, R):
    """lists that call each other more than once. They do not run full, which would happen later with picogfx, as its lists are shorter"""
    cl = p.m.sym['CL']; n = R.randrange(2, 5); l = [p.struct(*(('cl_create_sized', 0x6800 + 64 * i, R.choice([1024, 2048, 4096])))) for i in range(n)]
    for i, x in enumerate(l):
        p.call('cl_bind', (x,))
        for k in range(R.randrange(0, 9)): p.call('fill_rect', (20 * i + 2 * k, 9 * k, 12, 7, R.getrandbits(32) | 0xff000000))
        if i and R.random() < .6: p.call('cl_branch', (l[R.randrange(i)],)); p.call('fill_rect', (30 * i, 90, 20, 9, 0xffffffff))
        p.add('cl_almost_full', x); p.call('cl_return')
    p.call('cl_bind', (cl,)); p.call('bind_dst_tex', (p.target, 128, 128, 1, 512)); p.call('set_clip', (0, 0, 128, 128)); p.call('set_blend', (1, 0, -1, -1))
    for _ in range(3): p.call('cl_branch', (R.choice(l),)); p.call('draw_line', (3, 3, 90, R.randrange(128), 0xff00ffff))
    p.call('cl_submit', (cl,)); p.add('cl_wait', cl)
    for x in l: p.call('cl_destroy', (x,))
    p.call('cl_rewind', (cl,)); p.call('cl_bind', (cl,))

def tiles(p, R):
    """vector graphics while an order of pixels is switched on, which they have to set aside"""
    which = R.choice(['enable_tiling', 'enable_tiling_2x2']); p.add(which, 1); unknown(p, R) if R.random() < .6 else files(p, R)
    p.call('enable_tiling', (0,)); p.call('enable_tiling_2x2', (0,)); p.call('set_blend', (1, 0, -1, -1)); p.call('fill_rect', (70, 80, 30, 20, 0xff80ff40))

def holes(o, R, share):
    """takes fields of any kind out of a file"""
    for k in list(o) if isinstance(o, dict) else range(len(o)) if isinstance(o, list) else ():
        if isinstance(o, dict) and len(o) > 1 and R.random() < share: del o[k]
        else: holes(o[k], R, share)
    if isinstance(o, dict) and isinstance(o.get(9), list) and 8 not in o: o[8] = V([i / max(1, len(o[9]) - 1) for i in range(len(o[9]))])   # the original reads them at address 0

def damaged(p, R):
    """files without some of their fields, also those that hold lists"""
    old = fuzz_tsvg.document; share = R.choice([.05, .15, .3])
    fuzz_tsvg.document = lambda drawings, m: (holes(drawings, R, share), old(drawings, m))[1]
    try: data = make(random.Random(R.getrandbits(30)), p.chip)
    finally: fuzz_tsvg.document = old
    p.m.u.mem_write(p.data + 0x3000, data); p.call('vg_bind_font', (p.m.sym['vfont'],)); p.call('vg_stroke_set_dash_pattern', (0, 0))
    p.call('vg_draw_tsvg', (p.data + 0x3000,)); p.call('vg_stroke_set_dash_pattern', (0, 0))

def after(p, R):
    """a plain rectangle after one shape of a file; after more of them it depends on what the original has left in its stencil"""
    colour = lambda: U(0xff000000 | R.getrandbits(32) if R.random() < .5 else R.getrandbits(32)); stops = {8: V([0., 1.]), 9: V([colour(), colour()])}
    fill = R.choice([{1: colour()}, {1: colour(), 4: F(.5)}, {1: colour(), 2: T({0: F(10), 1: F(10), 2: F(90), 3: F(90), **stops})},
                     {1: colour(), 2: T({4: F(50), 5: F(50), 6: F(40), 11: F(40), 10: B(0), **stops}), 4: F(R.choice([.5, 1.]))}]); line = R.random() < .6
    if line: fill[3] = F(R.choice([.6, 1., 5.]))
    shape = R.choice([{0: B(4), 12: F(50), 13: F(50), 11: F(30)}, {0: B(1), 1: F(20), 2: F(20), 7: F(50), 8: F(40), 9: F(8), 10: F(8)}, {0: B(1), 1: F(20), 2: F(20), 7: F(50), 8: F(40)},
                      {0: B(2), 3: F(10), 4: F(10), 5: F(90), 6: F(70)}, {0: B(3), 12: F(50), 13: F(50), 9: F(40), 10: F(20)}, None])
    what = {4: T(shape)} if shape else {0: T({0: bytes([1, 2, 2, 0]), 1: V([20., 20., 90., 30., 40., 90.]), 3: V([0., 0., 128., 128.])})}
    p.m.u.mem_write(p.data + 0x3000, document([T({**what, 2 if line else 1: T(fill), 3: B(0)})], [1, 0, 0, 0, 1, 0, 0, 0, 1]))
    p.call('vg_draw_tsvg', (p.data + 0x3000,)); p.call('fill_rect', (R.choice([10, 30, 70]), R.choice([10, 30, 80]), 50, 40, R.choice([0xff80ff40, 0x80ff8040])))

def formats(p, R):
    for _ in range(20): p.add('texture_size', R.randrange(128), R.choice([0, 16, 32, 64]), R.randrange(1, 300), R.randrange(1, 300)); p.add('stride_size', R.randrange(128), R.choice([0, 16, 32, 64]), R.randrange(1, 300)); p.add('format_size', R.randrange(128))

def arcs(p, R):
    """paths of arcs, whose box the library has to find; not those without a length, which end a path with an error"""
    seg, v = [1], [number(R, 20, 100), number(R, 20, 100)]
    for _ in range(R.randrange(1, 4)):
        relative = R.choice([0, 16]); seg.append(9 | relative | R.choice([0, 32, 64, 96])); r = R.choice([0., 5., 20., 60.]); low, high = (-40, 40) if relative else (10, 118)
        v += [r, R.choice([r, number(R, 1, 50)]), R.choice([0., 90., 45., number(R, -400, 400)]), *R.choice([(number(R, low, high), number(R, low, high)), (number(R, low, high), 30.), (30., number(R, low, high))])]
    start(p, R.randrange(3)); p.call('vg_stroke_set_width', (number(R, .5, 6),)); p.put(SEGMENTS, '%dB' % len(seg), *seg); p.put(VALUES, '%df' % len(v), *v)
    p.call('vg_path_set_shape', (p.path, len(seg), p.data + SEGMENTS, len(v), p.data + VALUES)); p.add('vg_draw_path', p.path, p.paint); p.call('vg_path_clear', (p.path,))

def indexed(p, R):
    """paint with a picture of numbers and a table of colours, in every place a paint can be used"""
    for i in range(256): p.m.u.mem_write(p.data + 0x6000 + 4 * i, bytes([i, 255 - i, i * 7 & 255, 255]))
    p.put(0x3900, 'iiIIHHiIBB', 1024, 0, p.data + 0x6000, p.data + 0x6000, 256, 1, 1024, 0, 1, 0); p.put(0x3940, 'iiIIHHiIBB', 4096, 0, p.source, p.source, 64, 64, 64, 0, 44, 0)
    start(p, R.randrange(3)); p.call('vg_paint_set_type', (p.paint, 2)); p.call('vg_paint_set_lut_tex', (p.paint, p.data + 0x3900, p.data + 0x3940)); p.call('vg_paint_set_opacity', (p.paint, R.choice([1., .5]))); p.call('vg_stroke_set_width', (R.choice([.6, 5.]),))
    p.call('vg_set_blend', (R.choice([0x501, 1, 0x4000501]),)); kind = R.choice(['rect', 'circle', 'ellipse', 'rounded_rect', 'line'])
    if p.chip == 'h7s7' and kind in ('ellipse', 'rounded_rect'): p.call('vg_set_fill_rule', (R.randrange(2),))   # with the third the original runs a program it has not loaded
    p.add('vg_draw_' + kind, *{'rect': (10., 20., 70., 50.), 'circle': (60., 60., 40.), 'ellipse': (60., 60., 40., 20.), 'rounded_rect': (10., 20., 70., 50., 9., 9.), 'line': (10., 20., 90., 100.)}[kind], 0, p.paint)

def kept(p, R):
    """a ring has no matrix of its own; a gradient that is locked to it uses what the shapes before have left"""
    p.call('vg_reset_global_matrix'); p.call('vg_bind_font', (p.m.sym['vfont'],)); far = R.random() < .3; p.call('vg_handle_large_coords', (far, far))
    for _ in range(R.randrange(1, 4)):
        what = R.choice(['global', 'reset', 'path', 'path', 'shape', 'shape', 'file', 'ring']); p.put(MATRIX, '9f', *turned(R))
        start(p, R.randrange(2), R.choice([0xff40c0ff, 0x8040c0ff])); p.call('vg_stroke_set_width', (R.choice([.5, 1., 4.]),)); own = R.choice([0, p.data + MATRIX])
        if what == 'global': p.call('vg_set_global_matrix', (p.data + MATRIX,))
        elif what == 'reset': p.call('vg_reset_global_matrix')
        elif what == 'file': p.m.u.mem_write(p.data + 0x3000, make(random.Random(R.getrandbits(30)), p.chip, False)); p.call('vg_draw_tsvg', (p.data + 0x3000,)); p.call('vg_stroke_set_dash_pattern', (0, 0))
        elif what == 'path':
            p.call('vg_path_clear', (p.path,)); p.put(SEGMENTS, '4B', 1, 2, 2, 0); p.put(VALUES, '6f', 10, 10, 90, 20, 50, R.choice([80, 80, 400])); p.call('vg_path_set_shape', (p.path, 4, p.data + SEGMENTS, 6, p.data + VALUES))
            p.call('vg_path_set_matrix', (p.path, own)); p.add('vg_draw_path', p.path, p.paint)
        elif what == 'shape': kind = R.choice(['rect', 'circle', 'line', 'ellipse', 'rounded_rect']); p.add('vg_draw_' + kind, *{'rect': (10., 20., 70., 50.), 'circle': (60., 60., 40.), 'line': (10., 20., 90., 100.), 'ellipse': (60., 60., 40., 20.), 'rounded_rect': (10., 20., 70., 50., 9., 9.)}[kind], own, p.paint)
        else: p.add('vg_draw_ring', 60., 60., 30., 20., 300., p.paint)
    start(p, R.randrange(2)); p.call('vg_stroke_set_width', (9.,)); p.put(SEGMENTS, '3f', 0, .5, 1); p.put(VALUES, '12f', 255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255)
    p.call('vg_grad_set', (p.grad, 3, p.data + SEGMENTS, p.data + VALUES)); p.call('vg_paint_set_type', (p.paint, 1)); p.call('vg_paint_set_grad_linear', (p.paint, p.grad, 20., 20., 100., 80., 0))
    p.call('vg_paint_lock_tran_to_path', (p.paint, R.choice([1, 1, 1, 0]))); p.call('vg_stroke_set_cap_style', (R.choice([0, 1, 2]),) * 2); p.add('vg_draw_ring', *R.choice([(64., 64., 45.), (64., 64., 45.), (-300., 64., 390.)] if far else [(64., 64., 45.)]), 10., R.choice([200., 380.]), p.paint)
    p.call('vg_handle_large_coords', (0, 0)); p.call('vg_paint_lock_tran_to_path', (p.paint, 0)); p.call('vg_reset_global_matrix'); p.call('vg_path_clear', (p.path,)); p.call('vg_stroke_set_cap_style', (0, 0))

def outlines(p, R):
    """thin outlines, and wide ones that a matrix makes thin"""
    kind, shrink, f = R.choice(['rounded_rect', 'ellipse', 'circle', 'rect', 'ring']), R.random() < .5, lambda a, b: R.choice([float(R.randrange(a, b)), R.uniform(a, b)])
    start(p, 0, R.choice([0xff40c0ff, 0x8040c0ff])); p.call('vg_set_blend', (R.choice([0x501, 0x501, 1, 0x504, 0x4000501, 0x10501]),)); p.call('vg_stroke_set_cap_style', (0, 0)); p.call('vg_stroke_set_join_style', (R.randrange(3),))
    p.call('vg_stroke_set_width', (R.choice([.8, 1.5, 2., 3.] if shrink else [.3, .8, 1., 2., 5.3, R.uniform(1, 15)]),)); p.call('vg_set_quality', (R.choice([0, 0, 0, 2]),))
    k = R.uniform(.25, .95); p.put(MATRIX, '9f', *([k, 0, R.uniform(5, 40), 0, k * R.choice([1, R.uniform(.8, 1.2)]), R.uniform(5, 40), 0, 0, 1] if shrink else turned(R)))
    a = {'rounded_rect': (f(5, 40), f(5, 40), f(20, 70), f(20, 70), f(3, 14), f(3, 14)), 'ellipse': (f(30, 70), f(30, 70), f(8, 40), f(8, 40)), 'circle': (f(30, 70), f(30, 70), f(8, 40)),
         'rect': (f(5, 40), f(5, 40), f(20, 70), f(20, 70)), 'ring': (f(30, 70), f(30, 70), f(8, 40), 10., 300.)}[kind]
    if kind == 'ring': p.call('vg_set_global_matrix', (p.data + MATRIX,)); p.add('vg_draw_ring', *a, p.paint); p.call('vg_reset_global_matrix')
    else: p.add('vg_draw_' + kind, *a, p.data + MATRIX, p.paint)

def dusty(p, text, width, pattern, values, matrix=None, caps=(2, 2), join=0, color=0xff40c0ff, quality=0):
    """a path in letters: small ones are lines and curves of almost no length"""
    start(p, 0, color); p.call('vg_stroke_set_width', (width,)); p.call('vg_stroke_set_cap_style', caps); p.call('vg_stroke_set_join_style', (join,)); p.call('vg_set_quality', (quality,))
    if pattern: p.put(0x1700, '%df' % len(pattern), *pattern)
    p.call('vg_stroke_set_dash_pattern', (p.data + 0x1700 if pattern else 0, len(pattern))); p.call('vg_path_clear', (p.path,))
    p.put(SEGMENTS, '%dB' % len(text), *({'M': 1, 'L': 2, 'Q': 5, 'C': 6, 'Z': 0}[c.upper()] for c in text)); p.put(VALUES, '%df' % len(values), *values)
    p.call('vg_path_set_shape', (p.path, len(text), p.data + SEGMENTS, len(values), p.data + VALUES)); p.put(MATRIX, '9f', *(matrix or (1, 0, 0, 0, 1, 0, 0, 0, 1)))
    p.call('vg_path_set_matrix', (p.path, p.data + MATRIX if matrix else 0)); p.add('vg_draw_path', p.path, p.paint)

def dust(p, R):
    """parts of a path that are almost a point, with what the lines before have left for their caps and corners"""
    dusty(p, 'MLLZ', 3., (4., 3.), (47, 83, 67, 92, 87, 101)); dusty(p, 'ML', 3., (), (27, 23, 47, 32)); f = lambda: R.uniform(20, 110)
    for _ in range(R.choice([1, 1, 2, 2, 3])):
        text, v = '', []
        for _ in range(R.choice([1, 1, 2, 3])):
            text += 'M'; v += [f(), f()]
            for _ in range(R.randrange(4)):
                c, e, last = R.choice('llqcLQ'), R.choice([.0005, .001, .002, .003, .006]), v[-2:]; text += c
                v += [f() if c.isupper() else last[i] + R.uniform(-e, e) for _ in range({'L': 1, 'Q': 2, 'C': 3}[c.upper()]) for i in (0, 1)]
            if R.random() < .4: text += 'Z'
        pattern = () if R.random() < .5 else tuple(R.choice([2., 5., R.uniform(.5, 20)]) for _ in range(R.randrange(1, 5)))
        dusty(p, text, R.choice([.5, 1., 1.5, 4., R.uniform(1.1, 9)]), pattern, v, turned(R) if R.random() < .4 else None, (R.randrange(3), R.randrange(3)), R.randrange(3), R.choice([0xff40c0ff, 0xff40c0ff, 0x8040c0ff]), R.choice([0, 0, 1, 2]))
    p.call('vg_stroke_set_dash_pattern', (0, 0)); p.call('vg_path_set_matrix', (p.path, 0)); p.call('vg_path_clear', (p.path,)); p.call('vg_set_quality', (0,))

def faint(p, R):
    """lines thinner than a pixel with a colour and an opacity, in all blend modes: a step of the colour depends on what is rounded first"""
    for _ in range(4):
        if R.random() < .3: p.call('bind_dst_tex', (p.target, 128, 128, 18, 512)); p.call('bind_dst_tex', (p.target, 128, 128, 1, 512))
        start(p, 0, R.choice([0xff40c0ff, 0x8040c0ff, R.getrandbits(32)])); p.call('vg_set_blend', (R.choice([0x501, 0x501, 0x504, 0x4000501, 1, 0x101, 0x104]),))
        p.call('vg_paint_set_opacity', (p.paint, R.choice([.5, 1., round(R.uniform(.1, 1), 2)]))); p.call('vg_stroke_set_width', (R.choice([.6, .7, .35, round(R.uniform(.1, 1), 2)]),))
        x, y, w, h = (number(R, 5, 60) for _ in range(4)); p.put(MATRIX, '9f', 1, 0, 0, 0, 1, 0, 0, 0, 1); p.put(SEGMENTS, '4B', 1, 2, 2, 0); p.put(VALUES, '6f', x, y, x + w, y, x, y + h)
        p.call('vg_path_set_shape', (p.path, 4, p.data + SEGMENTS, 6, p.data + VALUES)); p.call('vg_path_set_matrix', (p.path, p.data + MATRIX))
        name, args = R.choice([('path', (p.path,)), ('ring', (x + 30, y + 30, w, 10., 280.)), ('rect', (x, y, w, h, 0)), ('line', (x, y, x + w, y + h, 0)), ('ellipse', (x + 30, y + 30, w, h, 0)), ('rounded_rect', (x, y, w, h, 9., 7., 0))])
        p.add('vg_draw_' + name, *args, p.paint)
    p.call('vg_path_clear', (p.path,)); p.call('vg_paint_set_opacity', (p.paint, 1.)); p.call('vg_set_blend', (0x501,))

def beyond(p, R):
    """paths of all segments with points far outside, which get cut"""
    p.call('vg_handle_large_coords', (1, 1)); start(p, R.choice([0, 0, 1, 2]), R.choice([0xff40c0ff, 0x8040c0ff])); p.call('vg_stroke_set_width', (R.choice([.7, 1.5, 4., 20.]),)); p.call('vg_set_quality', (0,))
    p.call('vg_stroke_set_join_style', (R.randrange(3),)); p.call('vg_stroke_set_cap_style', (R.randrange(3), R.randrange(3)))
    dash = R.choice([(), (), (9., 4.), (13., 5., 2.)]); p.put(0x5000, '4f', *dash, *[0.] * (4 - len(dash))); p.call('vg_stroke_set_dash_pattern', (p.data + 0x5000 if dash else 0, len(dash)))
    far = lambda: R.choice([number(R, 0, 128), number(R, 0, 128), number(R, -3000, 3000)]); segs = [1]; v = [far(), far()]
    for _ in range(R.randrange(1, 5)):
        s = R.choice([0, 1, 2, 5, 6, 10, 11]); segs.append(s); n = R.randrange(1, 4) * 2 if s > 6 else {1: 2, 2: 2, 5: 4, 6: 6}.get(s, 0)
        v += [float(n)] * (s > 6) + [far() for _ in range(n)]
    p.put(SEGMENTS, '%dB' % len(segs), *segs); p.put(VALUES, '%df' % len(v), *v); p.put(MATRIX, '9f', *turned(R))
    p.call('vg_path_set_shape', (p.path, len(segs), p.data + SEGMENTS, len(v), p.data + VALUES)); p.call('vg_path_set_matrix', (p.path, p.data + MATRIX)); p.add('vg_draw_path', p.path, p.paint)
    p.call('vg_stroke_set_dash_pattern', (0, 0)); p.call('vg_path_clear', (p.path,)); p.call('vg_handle_large_coords', (0, 0))

KINDS = [files, neighbours, buffers, blanks, needles, slivers, compressed, unknown, calls, tiles, damaged, after, formats, arcs, indexed, kept, outlines, dust, faint, beyond]

LEFTOVERS = {'dust', 'kept', 'beyond', 'dots', 'cut_codes', 'one_after_another', 'outlines'}

def drawn_alone(args, kind, seed):
    """The original draws caps and corners of an earlier outline where a path has no line of its own; picogfx does not. So a trial counts
    as the same if each of its shapes is, without the others before it."""
    def play(own, only):
        p = Direct(args[0] if own else args[1], args[2], own); draw, count = p.add, [0]
        def add(name, *rest):
            shape = name.startswith('vg_draw') or name.startswith('vg_print'); count[0] += shape
            return draw(name, *rest) if not shape or only in (0, count[0]) else None
        p.add = add; p.begin(); kind(p, random.Random(seed)); return p.end()[0], count[0]
    a, n = play(True, 0); b, _ = play(False, 0)
    return a == b or n > 1 and all(play(True, i)[0] == play(False, i)[0] for i in range(1, n + 1))

def main():
    args = arguments(__doc__, 3); first, count = (int(x) for x in args[3:5]) if len(args) > 4 else (0, 100)
    fresh = lambda: (Direct(args[0], args[2], True), Direct(args[1], args[2], False)); programs = fresh(); bad = 0
    for kind in KINDS:
        if args[5:] and kind.__name__ not in args[5:]: continue
        different, ends, left = [], 0, []; programs = fresh()   # the original writes beyond gradient tables made for a lower quality
        for seed in range(first, first + count):
            r = []
            if kind in (after, buffers) or hasattr(kind, 'alone'): programs = fresh()   # what lies in the stencil of the original counts, and buffers that were too small
            for p in programs:
                p.begin()
                try: kind(p, random.Random(seed)); r.append(p.end())
                except (UcError, RuntimeError) as e: r.append(str(e)[:60])
            a, b = r
            if isinstance(b, str): ends += 1
            if isinstance(a, str) or isinstance(b, str): programs = fresh()
            if a == b or isinstance(b, str) and not isinstance(a, str): continue                          # there is nothing to compare with
            pixels = -1 if isinstance(a, str) else sum(a[0][i:i + 4] != b[0][i:i + 4] for i in range(0, 65536, 4))
            if kind.__name__ in LEFTOVERS and pixels > 0 and a[1:] == b[1:] and drawn_alone(args, kind, seed): left.append(seed); continue
            different.append((seed, a if isinstance(a, str) else pixels, *(n for n, x, y in zip(('results', 'memory', 'vg error', 'error'), a[1:], b[1:]) if x != y)))
        bad += len(different); print('%-11s %d trials, %d different, %d without end in the original' % (kind.__name__, count, len(different), ends), different[:12], '%d with leftovers of earlier shapes' % len(left) if left else '', flush=True)
    sys.exit(bool(bad))

if __name__ == '__main__': main()
