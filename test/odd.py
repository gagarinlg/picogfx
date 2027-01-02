# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""Compares what depends on the last bit or on a rule that only few programs meet: paths that are closed several times, dashes that return to
their start, round shapes at half pixels and with matrices that make them flat, conical gradients beside the target, fill rules that do not
exist, paints that the chip does not have, boxes that are too small, programs of the user, the state after a gradient has been made, sizes of pictures with a negative width.

    python test/odd.py ELF_PICOGFX ELF_VENDOR h7s7|u5g9 [FIRST COUNT [KIND ...]]

Arguments are random. Picture, results and error codes have to be the same."""
import random
import rare
from special import MATRIX, SEGMENTS, TEXT, VALUES, start

FULL = 262000           # words of the command list: the original leaves out the rest of the drawing without an error
STOPS, COLORS, DASHES, BOX, PICTURE = 0x5000, 0x5100, 0x5200, 0x5300, 0x5400

def place(R, a, b):
    """any number, one with a few digits, a pixel or the middle of one"""
    return float(R.choice([round(R.uniform(a, b), 1), R.uniform(a, b), R.randrange(int(a), int(b)) + R.choice([0, .5])]))

def path(p, segments, values):
    p.put(SEGMENTS, '%dB' % len(segments), *segments); p.put(VALUES, '%df' % len(values), *values); p.put(MATRIX, '9f', 1, 0, 0, 0, 1, 0, 0, 0, 1)
    p.call('vg_path_clear', (p.path,)); p.call('vg_path_set_matrix', (p.path, p.data + MATRIX))
    p.call('vg_path_set_shape', (p.path, len(segments), p.data + SEGMENTS, len(values), p.data + VALUES)); p.add('vg_draw_path', p.path, p.paint)
    w = p.m.words(p.m.sym['CL'], 8)
    if not p.own and w[5] > FULL: raise RuntimeError('the list is full')

def pen(p, R, rule, dash):
    large = R.randrange(2); start(p, rule); p.call('vg_handle_large_coords', (large, large)); p.call('vg_stroke_set_width', (R.choice([.8, 4., 15.]),))
    p.call('vg_stroke_set_join_style', (R.randrange(3),)); p.call('vg_stroke_set_cap_style', (R.randrange(3), R.randrange(3)))
    p.put(DASHES, '4f', *dash, *[0.] * (4 - len(dash))); p.call('vg_stroke_set_dash_pattern', (p.data + DASHES if dash else 0, len(dash)))

def closed(p, R):
    """paths with runs of CLOSE, some far outside"""
    pen(p, R, R.choice([0, 0, 0, 1, 2]), R.choice([(), (), (9., 4.), (13., 5., 2.)]))
    far = lambda: R.choice([round(R.uniform(0, 128), 1)] * 4 + [round(R.uniform(-3000, 3000))]); segments = [1]; values = [far(), far()]
    for _ in range(R.randrange(1, 8)):
        s = R.choice([0, 0, 0, 1, 2, 2, 5, 6, 10, 11]); segments.append(s)
        if s >= 10: n = R.randrange(1, 4); values += [2. * n] + [far() for _ in range(2 * n)]
        else: values += [far() for _ in range({0: 0, 1: 2, 2: 2, 5: 4, 6: 6}[s])]
    path(p, segments, values); p.call('vg_stroke_set_dash_pattern', (0, 0)); p.call('vg_handle_large_coords', (0, 0))

def returning(p, R):
    """dashes along lines that end where they have begun, closed or not"""
    pen(p, R, 0, R.choice([(9., 4.), (13., 5., 2.)])); q = [round(R.uniform(0, 128), 1) for _ in range(8)]
    if R.random() < .6: q[5] = round(R.uniform(600, 3000) * R.choice([-1, 1]))
    k = R.randrange(8); closing = [(0,), (), (0, 2), (0,), (0,), (), (0, 0), (0,)][k]
    if k in (0, 1, 2, 7): path(p, [1, 11 if k == 7 else 10, *closing], q[:2] + [4.] + q[2:6] + (q[6:] if k == 2 else []))
    else: path(p, [1, 2, 2] + [2] * (k > 3) + list(closing), q[:6] + (q[:2] if k > 3 else []))
    p.call('vg_stroke_set_dash_pattern', (0, 0)); p.call('vg_handle_large_coords', (0, 0))

def round_shapes(p, R):
    rule = R.randrange(3); kind = R.choice(['ellipse', 'ellipse', 'circle', 'rounded_rect', 'rect']); n = lambda a, b: place(R, a, b)
    if p.chip == 'h7s7' and rule == 2 and kind != 'rect': rule = 1                     # there the original runs a program that it has not loaded
    start(p, rule); p.put(MATRIX, '9f', n(.4, 1.9), R.choice([0., n(-1, 1)]), n(-20, 60), R.choice([0., n(-1, 1)]), n(.4, 1.9), n(-20, 60), 0, 0, 1)
    how = R.randrange(3); p.call('vg_stroke_set_width', (n(.3, 9),))
    if how == 2: p.call('vg_set_global_matrix', (p.data + MATRIX,))
    a = (n(0, 90), n(0, 90), n(1, 50)) + ((n(1, 50),) if kind != 'circle' else ()) + ((n(1, 40), n(1, 40)) if kind == 'rounded_rect' else ())
    p.add('vg_draw_' + kind, *a, p.data + MATRIX if how == 1 else 0, p.paint); p.call('vg_reset_global_matrix')

def picture(p, R, last):
    at = p.source; p.put(PICTURE, 'iiIIHHiIBB', 16384, 0, at, at, 64, 64, 256, 0, 1, 0); p.m.u.mem_write(at, random.Random(7).randbytes(16384))
    p.call('vg_paint_set_tex', (p.paint, p.data + PICTURE)); p.call('vg_paint_set_tex_matrix', (p.paint, p.data + MATRIX)) if last[0] else None
    # with (0, 0, w) the original divides the matrix of the paint again with each drawing

def deep(p, R):
    """matrices with perspective. The original divides by w in the shapes that it draws without the stencil, and in nothing else"""
    n = lambda a, b: place(R, a, b); start(p, R.choice([0, 1, 1, 2]) if p.chip != 'h7s7' else R.randrange(2), R.choice([0xff40c0ff, 0x8040c0ff])); gradient(p, R)
    last = R.choice([(0, 0, R.uniform(.4, 2.5)), (R.uniform(-.003, .006), R.uniform(-.003, .006), 1), (.002, 0, .9)])
    p.put(MATRIX, '9f', R.uniform(.5, 1.6), R.uniform(-.4, .4), n(-20, 40), R.uniform(-.4, .4), R.uniform(.5, 1.6), n(-20, 40), *last)
    kind = R.choice([0, 0, 0, 1, 2, 4])
    if kind == 1: p.call('vg_paint_set_grad_linear', (p.paint, p.grad, 10., 20., 90., 80., 0))
    if kind == 4: p.call('vg_paint_set_grad_conical', (p.paint, p.grad, 60., 50., 4))
    if kind == 2: picture(p, R, last)
    p.call('vg_paint_set_type', (p.paint, kind)); p.call('vg_paint_set_opacity', (p.paint, R.choice([1., 1., .6]))); p.call('vg_stroke_set_width', (R.choice([.6, 1., 3., 12.]),))
    p.call('vg_set_blend', (R.choice([0x501, 0x501, 1, 0x4000501]),)); p.call('vg_stroke_set_cap_style', (R.choice([0, 0, 1]), R.choice([0, 0, 2]))); p.call('vg_set_quality', (R.choice([0, 0, 1, 2, 4]),))
    dash = R.random() < .2; p.put(DASHES, '2f', 9., 4.); p.call('vg_stroke_set_dash_pattern', (p.data + DASHES if dash else 0, 2 * dash)); way = R.randrange(2)
    if way: p.call('vg_set_global_matrix', (p.data + MATRIX,))
    for _ in range(2):
        s = R.choice(['line', 'line', 'rect', 'ellipse', 'circle', 'rounded_rect', 'path', 'ring'])
        a = {'line': (n(0, 128), n(0, 128), n(0, 128), n(0, 128)), 'rect': (n(0, 100), n(0, 100), n(2, 60), n(2, 60)), 'circle': (n(20, 110), n(20, 110), n(2, 50)),
             'ellipse': (n(20, 110), n(20, 110), n(2, 50), n(2, 50)), 'rounded_rect': (n(0, 90), n(0, 90), n(4, 60), n(4, 60), n(1, 20), n(1, 20)), 'ring': (60., 60., n(2, 50), n(0, 300), n(0, 500)), 'path': ()}[s]
        if s == 'path':
            p.put(SEGMENTS, '4B', 1, 2, 6, 0); p.put(VALUES, '10f', 20, 20, 90, 25, 110, 60, 80, 110, 30, 90)
            p.call('vg_path_set_shape', (p.path, 4, p.data + SEGMENTS, 10, p.data + VALUES)); p.call('vg_path_set_matrix', (p.path, 0 if way else p.data + MATRIX)); p.add('vg_draw_path', p.path, p.paint)
        elif s == 'ring': p.add('vg_draw_ring', *a, p.paint)
        else: p.add('vg_draw_' + s, *a, 0 if way else p.data + MATRIX, p.paint)
    p.call('vg_reset_global_matrix'); p.call('vg_stroke_set_dash_pattern', (0, 0)); p.call('vg_stroke_set_cap_style', (0, 0)); p.call('vg_set_quality', (0,)); p.call('vg_paint_set_opacity', (p.paint, 1.)); p.call('vg_set_blend', (0x501,))

def dashed_shapes(p, R):
    """whose last dash ends anywhere"""
    dash = R.choice([(9., 4.), (3., 2.), (20., 5.)]); start(p, 0, R.choice([0xff40c0ff, 0x8040c0ff])); p.call('vg_stroke_set_width', (R.choice([.6, 1., 3., 9.]),))
    p.call('vg_stroke_set_cap_style', (R.randrange(3), R.randrange(3))); p.put(DASHES, '2f', *dash); p.call('vg_stroke_set_dash_pattern', (p.data + DASHES, 2))
    kind = R.choice(['line', 'rect', 'rect', 'circle', 'ellipse', 'rounded_rect', 'ring', 'ring']); n = lambda a, b: place(R, a, b); x, y = n(10, 70), n(10, 70)
    if kind == 'ring': p.add('vg_draw_ring', 60., 60., float(R.randrange(5, 50)), round(R.uniform(0, 300), 1), round(R.uniform(0, 700), 1), p.paint)
    else: p.add('vg_draw_' + kind, x, y, *{'line': (x + n(1, 50), y + n(-9, 50)), 'circle': (n(1, 50),), 'rounded_rect': (n(1, 50), n(1, 50), n(1, 20), n(1, 20))}.get(kind, (n(1, 50), n(1, 50))), 0, p.paint)
    p.call('vg_stroke_set_dash_pattern', (0, 0))

def smooth(p, R):
    """the shapes with smooth edges that do not need the vector graphics"""
    n = lambda a, b: place(R, a, b); p.call('set_blend', (0x501, 0, -1, -1)); p.call('set_raster_color', (0xff8040c0,)); k = R.randrange(6); c = 0xff8040c0
    if k == 0: p.call('draw_rounded_rect_aa', (n(-5, 60), n(-5, 60), n(0, 90), n(0, 90), n(-2, 50), n(-1, 30), c))
    if k == 1: p.call('fill_rounded_rect_aa', (n(-5, 60), n(-5, 60), n(0, 90), n(0, 90), n(-2, 50), c))
    if k == 2: p.call('fill_circle_aa', (n(10, 110), n(10, 110), n(0, 60), c))
    if k == 3: p.call('draw_circle_aa', (n(10, 110), n(10, 110), n(0, 60), n(0, 30), c))
    if k == 4: p.call('raster_stroked_circle_aa', (n(10, 110), n(10, 110), n(0, 60), n(0, 30)))
    if k == 5: p.call('raster_stroked_arc_aa', (n(10, 110), n(10, 110), n(0, 60), n(0, 30), n(-360, 360), n(-360, 720)))

def gradient(p, R):
    p.put(STOPS, '2f', *R.choice([(0., 1.), (.2, .9)])); p.put(COLORS, '8f', 255., 0., 0., R.choice([255., 120.]), 0., 255., 0., 255.)
    p.call('vg_grad_set', (p.grad, 2, p.data + STOPS, p.data + COLORS))

def cones(p, R):
    """with the centre anywhere, also outside. With a clip rectangle the original paints beyond it on the STM32H7S7"""
    n = lambda a, b: place(R, a, b); start(p, R.randrange(2)); gradient(p, R); at = [R.choice([-5., 0., .5, 64., 128., 127.6, 200., n(0, 128)]) for _ in range(2)]
    p.call('vg_paint_set_type', (p.paint, 4)); p.call('vg_paint_set_grad_conical', (p.paint, p.grad, *at, R.choice([0, 4]))); p.call('vg_stroke_set_width', (n(.5, 20),))
    if p.chip != 'h7s7' and R.random() < .4: p.call('set_clip', (R.randrange(40), R.randrange(40), R.randrange(20, 90), R.randrange(20, 90)))
    k = R.randrange(4); x, y = n(-10, 138), n(-10, 138); m = 0
    if k == 0: path(p, [1, 2, 2, 2, 0], [n(-10, 138) for _ in range(8)])
    p.put(MATRIX, '9f', .9, .1, 0, -.2, 1.1, 2, 0, 0, 1); m = R.choice([0, p.data + MATRIX])
    if k == 1: p.add('vg_draw_rect', x, y, n(5, 120), n(5, 120), m, p.paint)
    if k == 2: p.add('vg_draw_circle', x, y, n(5, 120), m, p.paint)
    if k == 3: p.add('vg_draw_ring', x, y, n(5, 120), n(0, 300), n(0, 500), p.paint)
    p.call('set_clip', (0, 0, 128, 128))

def refused(p, R):
    """a fill rule that does not exist, then a shape that takes over the matrix of the refused one"""
    start(p, 1); p.put(TEXT, '4s', b'AB\0\0'); p.call('vg_set_fill_rule', (R.choice([3, 4, 77, 255]),)); k = R.randrange(4)
    p.call('vg_bind_font', (p.m.sym['vfont'],)); p.call('vg_set_font_size', (40.,))
    if k == 0: path(p, [1, 2, 2, 0], [place(R, 0, 120) for _ in range(6)])
    if k == 1: p.call('vg_print', (p.paint, p.data + TEXT, place(R, -10, 60), 10., 100., 90., 0, 0))
    if k == 2: p.call('vg_print_char', (p.paint, 65, place(R, -10, 60), 20., 0, 0))
    if k == 3: p.add('vg_draw_rect', 10., 20., 50., 40., 0, p.paint)
    p.add('vg_get_error')
    if p.chip == 'h7s7': p.call('vg_set_fill_rule', (1,)); p.add('vg_draw_circle', 50., 60., 30., 0, p.paint)     # see README for the other

def radial(p, R):
    """also on the chip that cannot do it"""
    start(p, R.randrange(2), R.getrandbits(32)); gradient(p, R); p.call('vg_paint_set_grad_radial', (p.paint, p.grad, 50., 50., 40., 0))
    p.call('vg_paint_set_opacity', (p.paint, R.choice([1., .5, .77]))); p.call('vg_paint_set_type', (p.paint, 3)); p.call('vg_set_blend', (R.choice([0x501, 1, 0x4000501]),))
    p.call('vg_stroke_set_width', (R.choice([.5, .8, 3.]),)); p.put(TEXT, '8s', b'AB AB\0\0\0'); p.call('vg_bind_font', (p.m.sym['vfont'],)); p.call('vg_set_font_size', (R.choice([15., 40.]),))
    for _ in range(2):
        k = R.randrange(6); x, y = (R.choice([10., -60., 110., 300., R.uniform(0, 100)]) for _ in range(2))
        if k < 2: p.call('vg_print', (p.paint, p.data + TEXT, x, y, 100., 90., 0, 0))
        elif k == 2: p.add('vg_draw_line', x, y, 50., 50., 0, p.paint)
        elif k == 3: p.add('vg_draw_rect', x, y, 40., 30., 0, p.paint)
        elif k == 4: p.add('vg_draw_circle', x, y, 30., 0, p.paint)
        else: p.add('vg_draw_ring', x, y, 30., 0., 200., p.paint)
        p.add('vg_get_error')
    p.call('vg_paint_set_opacity', (p.paint, 1.))

def left_over(p, R):
    """A new gradient stays bound as the picture, and its last colour stays set. Without a new mode the original draws into the gradient."""
    start(p, 1); p.call('bind_src_tex', (p.source, 64, 64, 0, 256, 0)); p.call('set_blend_blit', (1,)); p.call('blit', (90, 2))   # sets the matrix
    p.call(R.choice(['set_blend_fill', 'set_blend_blit']), (R.choice([1, 0x501, 0x504]),))
    k = R.randrange(3)
    if k == 1: p.call('fill_rect', (3, 4, 20, 20, 0xffffffff))
    if k == 2: p.call('blit', (80, 70))
    gradient(p, R); p.call(R.choice(['set_blend_fill', 'set_blend_blit']), (R.choice([1, 0x501, 0x504]),)); p.call('blit', (30, 30))

def sizes(p, R):
    for _ in range(40):
        a = R.randrange(128), R.choice([0, 16]), R.choice([0, 1, 2, 3, 5, 7, 8, 33, 640, 70000, -1, -2, -3, -4, -7, -9, -640]) & 0xffffffff
        p.add('stride_size', *a); p.add('texture_size', *a, R.choice([0, 1, 3, 6, -1, -5]) & 0xffffffff)

def boxes(p, R):
    """paths whose box, given by the program, is too small"""
    large = R.randrange(2); start(p, R.randrange(3)); p.call('vg_handle_large_coords', (large, large)); p.call('vg_stroke_set_width', (R.choice([.7, 3., 9.]),)); far = R.random() < .3
    segments = [1]; values = [R.uniform(0, 128) for _ in range(2)]
    for _ in range(R.randrange(2, 5)):
        s = R.choice([2, 2, 5, 6]); segments.append(s); values += [R.uniform(-30, 160) * (R.choice([1, 1, 8]) if far else 1) for _ in range({2: 2, 5: 4, 6: 6}[s])]
    if R.random() < .5: segments.append(0)
    x, y = (sorted(R.uniform(-10, 140) for _ in range(2)) for _ in range(2)); p.put(BOX, '4f', x[0], y[0], x[1], y[1])
    p.put(SEGMENTS, '%dB' % len(segments), *segments); p.put(VALUES, '%df' % len(values), *values)
    p.put(MATRIX, '9f', *R.choice([(1, 0, 0, 0, 1, 0, 0, 0, 1), (.9, .2, 4, -.1, 1.1, 2, 0, 0, 1)])); p.call('vg_path_clear', (p.path,)); p.call('vg_path_set_matrix', (p.path, p.data + MATRIX))
    p.call('vg_path_set_shape_and_bbox', (p.path, len(segments), p.data + SEGMENTS, len(values), p.data + VALUES, p.data + BOX)); p.add('vg_draw_path', p.path, p.paint)
    p.call('vg_handle_large_coords', (0, 0))

def programs(p, R):
    """Programs of the user stay in the memory where the original does not put its own: that is in the first words, and in the last eight."""
    words = (0xc0002, 0x80000000 | 1 | 1 << 2 | 1 << 14 | 4 << 16 | 4 << 11), (0xc0002, 0x80000009); start(p, 1)   # picture * C1, picture
    free = range(3, 7) if p.chip == 'h7s7' else range(3, 19); loaded = {}
    def load():
        at = R.choice(free); loaded[at] = R.randrange(2); w = words[loaded[at]]; p.put(0x5400, '2I', *w)
        if R.random() < .3:
            for r, v in zip((0xc4, 0xc8, 0xcc), (at, *w)): p.call('cl_add_cmd', (r, v))
        else: p.call('load_frag_shader', (p.data + 0x5400, 1, at))
    def submit():
        cl = p.m.sym['CL']; p.call('cl_submit', (cl,)); p.call('cl_rewind', (cl,)); p.call('cl_bind', (cl,))
    def library():
        k = R.randrange(4); n = lambda: R.randrange(100)
        p.call(R.choice(['set_blend_fill', 'set_blend_blit']), (R.choice([1, 0x501, 0x504, 0x20000501, 0x8000501]),))
        if k == 0: p.call('fill_rect', (n(), n(), 20, 20, R.getrandbits(32)))
        if k == 1: p.call('set_blend_blit', (0x501,)); p.call('bind_src_tex', (p.source, 64, 64, 0, 256, 0)); p.call('blit', (n(), n()))
        if k == 2: p.call('fill_circle', (n(), n(), 15, R.getrandbits(32)))
        if k == 3: p.add('vg_draw_circle', float(n()), float(n()), 20., 0, p.paint)
    def use():
        p.call('set_blend_blit', (1,)); p.call('bind_src_tex', (p.source, 64, 64, 0, 256, 0)); p.call('set_const_color', (R.getrandbits(32) | 0xff000000,)); at = R.choice([*loaded])
        if R.random() < .3: p.call('cl_add_cmd', (0x11c, 0x141f8000 | at))
        else: p.call('set_frag_ptr', (0x141f8000 | at,))
        for _ in range(R.randrange(1, 4)):
            p.call('blit', (R.randrange(100), R.randrange(100)))
            if R.random() < .4: submit()
    load()
    for _ in range(R.randrange(3, 12)): R.choice([load, library, library, use, use, submit])()
    use()

def orders(p, R):
    """an order of pixels that is switched on after there has been a compressed target"""
    p.call('bind_dst_tex', (p.target, 128, 128, R.choice([18, 22, 23, 76, 77, 11]), 512)); p.call('bind_dst_tex', (p.target, 128, 128, 1, 512))
    for name in ('enable_tiling', 'enable_tiling_2x2'):
        if R.random() < .6: p.add(name, 1)
    R.choice([rare.unknown, rare.files, rare.arcs, round_shapes, cones])(p, R)
    p.call('enable_tiling', (0,)); p.call('enable_tiling_2x2', (0,)); p.call('set_blend', (1, 0, -1, -1)); p.call('fill_rect', (70, 80, 30, 20, 0xff80ff40))

def modes(p, R):
    """any operations and factors together, with any texture as the background"""
    p.call('bind_src_tex', (p.source, 64, 64, 0, 256, 0)); p.call('bind_src2_tex', (p.source, 64, 64, 0, 256, 0)); p.call('set_const_color', (0x80ff4020,)); p.call('set_src_color_key', (0xff00ffff,)); p.call('set_dst_color_key', (0xff302010,))
    p.m.u.mem_write(p.source, R.randbytes(16384))
    for _ in range(4):
        mode = R.randrange(12) | R.randrange(12) << 8
        for b in range(20, 32): mode |= (R.random() < .25) << b
        p.call('set_blend', (mode, *(R.choice(t) & 0xffffffff for t in ((0, -1), (1, 2, -1), (-1, 0, 1, 2))))); p.call('blit', (R.randrange(64), R.randrange(64)))

# the original draws leftovers of earlier pictures: stencils, and dashes in place of points
closed.alone = dashed_shapes.alone = refused.alone = programs.alone = True
rare.KINDS = [closed, returning, boxes, programs, orders, modes, round_shapes, deep, dashed_shapes, smooth, cones, refused, radial, left_over, sizes]
rare.__doc__ = __doc__

if __name__ == '__main__': rare.main()
