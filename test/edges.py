# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""Compares input at the edge of what makes sense: negative sizes and line widths, lines without width, segment codes that do not exist, arcs
without length, matrices that make everything flat, paints whose type does not fit the gradient they were given, masks that are missing, thin
outlines after a compressed target, a temporary clip rectangle around vector shapes, font sizes before the font, lines through the corners of the range and along
its border, styles and slots that do not exist, perspective on large shapes, several mistakes at once, fonts of both versions.

    python test/edges.py ELF_PICOGFX ELF_VENDOR h7s7|u5g9 [FIRST COUNT [KIND ...]]

Arguments are random. Picture, results and error codes have to be the same."""
import math
import struct
import rare
from rare import turned
from odd import DASHES, gradient, path, pen, picture, place
from special import IDENTITY, MATRIX, SEGMENTS, TEXT, VALUES, start

def rules(p): return [0, 1, 2] if p.chip != 'h7s7' else [0, 1]     # there the original fills round shapes with a program that it has not loaded

def turned(R, far=40):
    """upright, sheared, turned or smaller"""
    u = R.uniform; a = u(-3, 3)
    m = R.choice([(u(.3, 2), 0, 0, u(.3, 2)), (u(.5, 1.6), u(-.9, .9), u(-.9, .9), u(.5, 1.6)), (math.cos(a), -math.sin(a), math.sin(a), math.cos(a)), (u(.1, .6), u(-.1, .1), u(-.1, .1), u(.1, .6))])
    return m[0], m[1], u(0, far), m[2], m[3], u(0, far), 0, 0, 1

def shape(p, R, kinds, matrix, sign=(1,)):
    """one of the shapes with a random size"""
    k = R.choice(kinds); at = lambda: place(R, 10, 90); size = lambda a=2: place(R, a, 60) * R.choice(sign)
    a = {'rect': lambda: (at(), at(), size(), size()), 'rounded_rect': lambda: (at(), at(), size(), size(), place(R, 1, 20) * R.choice(sign), place(R, 1, 20)), 'line': lambda: (at(), at(), at(), at()),
         'ellipse': lambda: (at(), at(), size(), size()), 'circle': lambda: (at(), at(), place(R, 0, 50)), 'ring': lambda: (at(), at(), place(R, 2, 50), place(R, -400, 400), place(R, -400, 400))}[k]()
    p.add('vg_draw_' + k, *a, *(() if k == 'ring' else (matrix,)), p.paint); p.add('vg_get_error')

def reset(p):
    p.call('vg_stroke_set_dash_pattern', (0, 0)); p.call('vg_stroke_set_cap_style', (0, 0)); p.call('vg_stroke_set_join_style', (0,)); p.call('vg_stroke_set_width', (1.,))
    p.call('vg_paint_set_opacity', (p.paint, 1.)); p.call('vg_paint_set_type', (p.paint, 0)); p.call('vg_reset_global_matrix'); p.call('vg_set_quality', (0,))

SHAPES = ['rect', 'rounded_rect', 'line', 'ellipse', 'circle', 'ring']

def negative(p, R):
    """sizes, radii and line widths below zero"""
    start(p, R.choice(rules(p))); p.put(MATRIX, '9f', *turned(R)); p.put(DASHES, '2f', 7., 4.); p.call('vg_stroke_set_width', (R.choice([1., 3., .5, 8., -1., -6., 0.]),)); p.call('vg_paint_set_opacity', (p.paint, R.choice([1., .5])))
    if R.random() < .3: p.call('vg_stroke_set_dash_pattern', (p.data + DASHES, 2))
    if R.random() < .2: p.call('vg_stroke_set_cap_style', (R.randrange(3), R.randrange(3))); p.call('vg_stroke_set_join_style', (R.randrange(3),))
    shape(p, R, SHAPES, R.choice([0, p.data + MATRIX]), (1, -1)); reset(p)

def without_width(p, R):
    """with every kind of paint"""
    start(p, R.choice(rules(p))); gradient(p, R); p.put(MATRIX, '9f', *turned(R)); kind = R.randrange(5)
    if kind == 1: p.call('vg_paint_set_grad_linear', (p.paint, p.grad, 5., 5., 100., 90., 0))
    if kind == 2: picture(p, R, IDENTITY[6:])
    if kind == 3: p.call('vg_paint_set_grad_radial', (p.paint, p.grad, 50., 50., 60., 0))
    if kind == 4: p.call('vg_paint_set_grad_conical', (p.paint, p.grad, 50., 50., 4))
    p.call('vg_paint_set_type', (p.paint, kind)); p.call('vg_paint_set_opacity', (p.paint, R.choice([1., .5]))); p.call('vg_set_quality', (R.choice([0, 2]),)); p.call('vg_stroke_set_width', (R.choice([0., 0., -2., 1e-3]),))
    cap = R.randrange(2); p.call('vg_stroke_set_cap_style', (cap, cap)); shape(p, R, SHAPES, R.choice([0, p.data + MATRIX])); reset(p)

NUMBERS = {0: 0, 1: 2, 2: 2, 3: 1, 4: 1, 5: 4, 6: 6, 7: 2, 8: 4, 9: 5}

def codes(p, R):
    """Segments that do not exist are lines. Bit 7 is left out: the original marks lines along the border with it."""
    start(p, R.randrange(3)); p.call('vg_stroke_set_width', (R.choice([.6, 2., 9.]),)); segments, values = [1], [place(R, 0, 120), place(R, 0, 120)]
    for _ in range(R.randrange(2, 7)):
        c = R.choice([R.randrange(128), R.choice([2, 6, 10, 18])]); k = c & 15; segments.append(c)
        values += [4.] + [place(R, 0, 120) for _ in range(4)] if k in (10, 11) else [place(R, 5, 120) for _ in range(NUMBERS.get(k, 2))]
    path(p, segments, values); o = p.data + 0x2000; p.call('vg_path_get_bbox', (p.path, o, o + 4, o + 8, o + 12)); p.add('vg_get_error')

def arcs(p, R):
    """without length, inside and outside of the target and the clip rectangle"""
    if R.random() < .4: p.call('bind_dst_tex', (p.target, 128, 128, 77, 512)); p.call('bind_dst_tex', (p.target, 128, 128, 1, 512))
    start(p, R.randrange(3)); p.call('vg_stroke_set_width', (R.choice([1., 9.]),)); x, y = R.choice([(64., 64.), (64., 20.), (-4., 64.), (-40., 64.), (135., 60.), (200., 60.), (60., 200.), (60., -30.)])
    if R.random() < .6: p.call('set_clip', (12, 1, 32, 20))
    k = R.randrange(3)
    if k == 0: p.add('vg_draw_ring', x - 10, y, 10., 0., -5., p.paint)
    if k == 1: path(p, [1, 9], [x, y, 10., 10., 0., x, y])
    if k == 2: path(p, [1, 2, 9, 2], [x - 20, y + 3, x, y, 10., 10., 0., x, y, x + 5, y + 9])
    p.add('vg_get_error'); p.call('set_clip', (0, 0, 128, 128)); reset(p)

def flat(p, R):
    """matrices that leave nothing of one direction or of both"""
    row = lambda none: [0, 0, R.uniform(-60, 190)] if none else [R.choice([0, 1, 1, .3, -2, .0005]), R.choice([0, 0, .5, 1]), R.uniform(-60, 190)]
    k = R.choice([1, 2, 3]); m = row(k & 1) + row(k & 2); start(p, R.randrange(3)); p.call('vg_stroke_set_width', (R.choice([1., 3., 20.]),))
    if not any(m[i] for i in (0, 1, 3, 4)): m[0] = 1                                # with nothing at all the original calculates 0 / 0
    far = lambda: R.choice([R.uniform(0, 128), R.uniform(-700, 1800)]); p.put(SEGMENTS, '3B', 1, 2, 2); p.put(VALUES, '6f', *[far() for _ in range(6)]); p.put(MATRIX, '9f', *m, 0, 0, 1)
    p.call('vg_path_clear', (p.path,)); p.call('vg_path_set_matrix', (p.path, p.data + MATRIX)); p.call('vg_path_set_shape', (p.path, 3, p.data + SEGMENTS, 6, p.data + VALUES)); p.add('vg_draw_path', p.path, p.paint)
    p.add('vg_get_error'); reset(p)

def mixed_paints(p, R):
    """gradients set one after the other, and a type that need not fit"""
    start(p, R.randrange(2) if p.chip == 'h7s7' else R.randrange(3)); gradient(p, R); p.call('vg_stroke_set_width', (R.choice([1., 8.]),)); n = lambda a=0, b=120: place(R, a, b); cone = False
    for _ in range(R.randrange(1, 5)):
        mode = R.choice([0, 1, 2, 3, 4, 8, 9, 12, 13]); k = R.randrange(5); q = p.paint, p.grad, n(), n()
        if k == 0: p.call('vg_paint_set_grad_linear', (*q, n(), n(), mode))
        if k == 1: p.call('vg_paint_set_grad_radial', (*q, n(5, 90), mode))
        if k == 2: p.call('vg_paint_set_grad_radial2', (*q, n(5, 90), n(5, 90), mode))
        if k == 3: p.call('vg_paint_set_grad_conical', (*q, mode)); cone = True
        if k == 4: p.call('vg_paint_set_type', (p.paint, R.randrange(5)))
        if _ == 0 and k == 4: p.call('vg_paint_set_grad_linear', (*q, n(), n(), mode))
    p.call('vg_paint_set_type', (p.paint, R.choice([1, 3, 4] if cone else [1, 3])))  # a cone without numbers is drawn with what the memory held
    shape(p, R, ['rect', 'ring', 'line'], 0); p.call('vg_paint_set_grad_linear', (p.paint, p.grad, 1., 1., 9., 9., 0)); reset(p)

def thin_outlines(p, R):
    """also through the stencil, for which the original cuts them to a frame"""
    if R.random() < .5: p.call('bind_dst_tex', (p.target, 128, 128, 77, 512)); p.call('bind_dst_tex', (p.target, 128, 128, 1, 512))
    start(p, 0, R.choice([0xff40c0ff, 0x8040c0ff])); gradient(p, R); p.call('vg_paint_set_grad_linear', (p.paint, p.grad, 5., 5., 100., 90., 0)); p.call('vg_paint_set_type', (p.paint, R.randrange(2)))
    p.put(MATRIX, '9f', *turned(R)); p.call('vg_stroke_set_width', (R.choice([.2, .5, .8, 1., 1.5, 2.5]),)); p.call('vg_paint_set_opacity', (p.paint, R.choice([1., .6]))); p.call('vg_set_quality', (R.choice([0, 0, 2]),))
    p.call('vg_stroke_set_join_style', (R.randrange(3),)); p.call('vg_stroke_set_cap_style', R.choice([(0, 0), (0, 0), (1, 2)])); everywhere = R.randrange(2)
    if everywhere: p.call('vg_set_global_matrix', (p.data + MATRIX,))
    if R.random() < .3:
        p.put(TEXT, '4s', b'AB\0\0'); p.call('vg_bind_font', (p.m.sym['vfont'],)); p.call('vg_set_font_size', (R.choice([12., 25., 40., 70.]),))
        p.call('vg_print', (p.paint, p.data + TEXT, place(R, 0, 40), place(R, 0, 60), 128., 128., 0, 0 if everywhere else p.data + MATRIX))
    else: shape(p, R, SHAPES[:5], 0 if everywhere else p.data + MATRIX)
    reset(p)

def temporary(p, R):
    """a clip rectangle for a while, which ends with the first shape that needs the stencil"""
    start(p, R.choice(rules(p))); p.put(MATRIX, '9f', *turned(R)); p.call('vg_stroke_set_width', (R.choice([1., 6.]),)); p.put(DASHES, '2f', 7., 8.)
    if R.random() < .5: p.call('vg_stroke_set_dash_pattern', (p.data + DASHES, 2))
    p.call('set_clip_temp', (30, 26, 30, 20)); p.call('vg_paint_set_opacity', (p.paint, R.choice([1., .5])))
    for _ in range(R.randrange(1, 4)): shape(p, R, SHAPES, R.choice([0, p.data + MATRIX]))
    p.call('set_clip_pop'); p.call('set_clip', (0, 0, 128, 128)); reset(p)

def no_mask(p, R):
    """masking is on, but there is no mask"""
    start(p, R.choice(rules(p))); gradient(p, R); p.call('vg_paint_set_grad_linear', (p.paint, p.grad, 10., 10., 90., 90., 0)); p.call('vg_paint_set_type', (p.paint, R.randrange(2))); p.call('vg_stroke_set_width', (5.,))
    p.call('vg_masking', (1,)); shape(p, R, SHAPES, 0); p.call('vg_masking', (0,)); shape(p, R, SHAPES, 0); reset(p)

def font_sizes(p, R):
    """set before, after and between the fonts, and for a font that is not there any more"""
    start(p, 1); p.put(TEXT, '4s', b'AB\0\0'); fonts = [p.m.sym['vfont'], p.m.sym['vfont2'], 0]; bound = 0; p.call('vg_bind_font', (0,))
    for _ in range(R.randrange(2, 7)):
        k = R.randrange(3)
        if k == 0: bound = R.choice(fonts); p.call('vg_bind_font', (bound,))
        if k == 1: p.call('vg_set_font_size', (R.choice([12., 30., 55.]),))
        if k == 2 and bound: p.call('vg_print', (p.paint, p.data + TEXT, place(R, 0, 50), place(R, 0, 50), 128., 128., 0, 0))
        p.add('vg_get_error')
    p.call('vg_bind_font', (fonts[0],)); p.call('vg_set_font_size', (20.,))

def wrapped(p, R):
    """text in columns of every width"""
    t = R.choice([b'Hello you and me too, all of us', b'aa  bb   cc dd\nee ff gg', b'one', b'wwwwwwwwwwwwwwwwwwwwwww ww', b'a\xc3\xa4 \xc3\xb6\xc3\xbc b\xe2\x82\xac c']) + b'\0'
    start(p, 1); p.call('vg_bind_font', (p.m.sym[R.choice(['vfont', 'vfont2'])],)); p.call('vg_set_font_size', (20.,)); p.put(0x5000, '%ds' % len(t), t)
    p.call('vg_print', (p.paint, p.data + 0x5000, 5., 6., R.choice([0., 20., 45., 90., 300., -50.]), 100., R.randrange(64), 0))

def bends(p, R):
    """corners that are nearly straight, in the middle of a dash"""
    w, e = R.uniform(0, 2 * math.pi), R.uniform(-.08, .08); l, k = R.uniform(10, 50), R.uniform(10, 50); start(p, 0); p.call('vg_stroke_set_width', (R.choice([4., 12.]),)); p.call('vg_stroke_set_join_style', (R.randrange(3),))
    p.put(DASHES, '2f', 9., 4.); p.call('vg_stroke_set_dash_pattern', (p.data + DASHES, 2))
    path(p, [1, 2, 2], [round(t, 1) for t in (64 - l * math.cos(w), 64 - l * math.sin(w), 64, 64, 64 + k * math.cos(w + e), 64 + k * math.sin(w + e))]); reset(p)

WINDOW = -504., 1528.                                              # where the original cuts lines that are too long

def corners(p, R):
    """lines exactly through a corner of the range, or that end exactly on its border"""
    pen(p, R, R.randrange(3), R.choice([(), (), (9., 4.)])); p.call('vg_handle_large_coords', (1, 1)); near = R.choice([0., 0., 5e-4, -5e-4, .01])
    if R.random() < .5:
        x, y = R.choice(WINDOW), R.choice(WINDOW); dx, dy = R.choice([(1, 1), (1, -1), (2, 1), (1, 3), (1, 0), (0, 1), (.5, -2)]); t, u = R.choice([64., 200., 1024., 3000.]), R.choice([64., 500., 2500.])
        line = [x - t * dx + near, y - t * dy, x + u * dx + near, y + u * dy]
    else:
        border, across = R.choice(WINDOW), R.randrange(2); on, away = [R.choice([40., 0., 64.5, border])] * 2, [R.choice([40., 0., 90., -700.])] * 2
        on[across] = border + near; away[across] = border + R.choice([100., 900., 3000., -100., -900., -3000.]); line = [*on, *away] if R.random() < .5 else [*away, *on]
    f = [place(R, 5, 120) for _ in range(4)]
    path(p, *R.choice([([1, 2, 2, 0], line + f[:2]), ([1, 2, 2, 2], f[:2] + line + f[2:])])); p.add('vg_draw_line', *line, 0, p.paint); p.call('vg_handle_large_coords', (0, 0)); reset(p)

def styles(p, R):
    """joins and caps that do not exist"""
    pen(p, R, 0, R.choice([(), (9., 4.), (13., 5., 2.)])); p.call('vg_stroke_set_join_style', (R.choice([3, 4, 7, 100, 255]),)); p.call('vg_stroke_set_cap_style', tuple(R.choice([0, 1, 2, 3, 4, 8, 255]) for _ in range(2)))
    path(p, [1, 2, 5, 2] + [0] * R.randrange(2), [place(R, 5, 120) for _ in range(10)]); shape(p, R, SHAPES[:3], 0); p.call('vg_handle_large_coords', (0, 0)); reset(p)

def perspective(p, R):
    """on shapes of every size, also if a part of them is behind the viewer"""
    u = R.uniform; large = R.randrange(2); start(p, R.randrange(2)); p.call('vg_handle_large_coords', (large, large)); p.call('vg_stroke_set_width', (R.choice([1., 5.]),)); r = R.choice([20., 100., 500., 1500., 3000.]); s = r * u(.3, 1)
    p.put(MATRIX, '9f', u(.5, 1.5), u(-.3, .3), u(0, 40), u(-.3, .3), u(.5, 1.5), u(0, 40), u(-.005, .005), u(-.005, .005), 1.); x, y = u(0, 128), u(0, 128); m = p.data + MATRIX, p.paint
    k = R.choice(['circle', 'ellipse', 'rect', 'line', 'rounded_rect']) if p.chip != 'h7s7' else R.choice(['rect', 'line'])
    a = {'circle': (x, y, r), 'ellipse': (x, y, r, s), 'rect': (x - r, y - s, 2 * r, 2 * s), 'rounded_rect': (x - r, y - s, 2 * r, 2 * s, 9., 9.), 'line': (x, y, x + r, y + s)}[k]
    p.add('vg_draw_' + k, *map(float, a), *m); p.call('vg_handle_large_coords', (0, 0)); reset(p)

def mistakes(p, R):
    """several at once: all of them are reported, or only the first"""
    start(p, R.choice([0, 1, 3, 9])); large = R.randrange(2); p.call('vg_handle_large_coords', (large, large)); p.put(MATRIX, '9f', *R.choice([[1, 0, 0, 0, 1, 0, 0, 0, 1], [0] * 9]))
    p.call('vg_paint_set_opacity', (p.paint, R.choice([1., -.5]))); p.call('vg_stroke_set_width', (R.choice([1., 0., -2.]),)); p.call('vg_paint_set_type', (p.paint, R.randrange(2))); p.call('vg_set_quality', (R.choice([0, 2]),))
    x = R.choice([(10., 50., 30.), (10., 50., 3000.), (10., 50., 40000.), (-90., -50., -30.), (3000., 3500., 3200.)]); segments = [1, 2, 2]; values = [x[0], 10., x[1], 20., x[2], 60.]
    p.put(SEGMENTS, '3B', *segments); p.put(VALUES, '6f', *values); p.call('vg_path_clear', (p.path,)); p.call('vg_path_set_matrix', (p.path, p.data + MATRIX)); p.call('vg_path_set_shape', (p.path, 3, p.data + SEGMENTS, 6, p.data + VALUES))
    p.add('vg_draw_path', p.path, p.paint); p.add('vg_get_error'); at = p.data + MATRIX
    p.add(*R.choice([('vg_draw_line', 20., 19., 3500., 48., at, p.paint), ('vg_draw_rect', 20., 19., 3500., 18., at, p.paint), ('vg_draw_ring', 20., 19., 3500., 0., 200., p.paint)])); p.add('vg_get_error')
    p.call('vg_handle_large_coords', (0, 0)); reset(p)

def slots(p, R):
    """pictures from every texture slot and from some that do not exist, turned by angles that do not exist"""
    p.call('bind_tex', (1, p.source, 64, 64, 1, 256, 0)); p.call('bind_tex', (2, p.source, 32, 48, 1, 256, 0)); p.call('bind_tex', (3, p.source + 256, 40, 40, 1, 256, 0)); p.call('set_tex_color', (0xff8040c0,))
    p.call('set_blend', (R.choice([1, 0x501]), 0, R.choice([1, 2, 3, 4, 16, 64, 200]), R.choice([-1, 0xffffffff, 7])))
    name, *a = R.choice([('blit', 5, 5), ('blit_rounded', 6, 4, 7), ('blit_rect_fit', 5, 6, 70, 50), ('blit_subrect', 5, 5, 30, 30, 3, 4), ('blit_subrect_fit', 5, 5, 60, 60, 3, 4, 20, 20), ('blit_rotate', 60, 60, R.choice([0, 1, 2, 3, 13, 17, 90]))])
    p.call(name, a); p.call('set_blend', (1, 0, -1, -1)); p.call('fill_rect', (100, 100, 9, 9, 0xffffffff))

def dots(p, R):
    """dashes and gaps without length, with every kind of end, also if the numbers change after the pattern was set"""
    pattern = p.data + 0x3e00; numbers = lambda: [R.choice([0., 0., .3, .5, 1., 2.5, 4., 7.]) for _ in range(R.choice([2, 2, 4]))]; near = lambda: [R.choice([place(R, 0, 120), float(R.randrange(120))]) for _ in range(2)]
    start(p, R.choice([0, 0, 0, 1])); p.call('vg_stroke_set_cap_style', (R.randrange(3), R.randrange(3))); p.call('vg_stroke_set_join_style', (R.randrange(3),)); p.call('vg_stroke_reset_dash_phase', (R.randrange(2),))
    for _ in range(R.choice([1, 2, 3])):
        v = numbers(); v[1] += sum(v[1::2]) < 1; p.put(0x3e00, '%df' % len(v), *v); p.call('vg_stroke_set_width', (R.choice([.7, 1., 3., 6., 11.]),))
        p.call('vg_stroke_set_dash_pattern', (pattern, len(v))); p.call('vg_stroke_set_dash_phase', (R.choice([0., 0., .5, 3., -2.]),)); p.add('vg_get_error')
        if R.random() < .3: w = numbers(); w[1] += sum(w[1::2]) < 1; p.put(0x3e00, '%df' % min(len(v), len(w)), *w[:len(v)])
        segments, values = [1], near()
        for _ in range(R.randrange(1, 6)):
            c = R.choice([2, 2, 2, 2, 5, 1, 0]); segments.append(c)
            if c: values += near() + (near() if c == 5 else [])
        k = R.randrange(5)
        if k > 1: path(p, segments, values)
        else: shape(p, R, ['rect', 'line', 'ring', 'ellipse'] if k else ['line'], 0)
        p.add('vg_get_error')
    p.call('vg_stroke_set_dash_pattern', (0, 0)); reset(p)

def cut_codes(p, R):
    """any segment codes, also those that do not exist, in paths that have to be cut; without dashes, for which the README names a difference"""
    far = lambda: R.choice([place(R, 0, 128)] * 3 + [R.uniform(-3000, 3000)]); segments, values = [1], [far(), far()]
    start(p, R.randrange(3)); p.call('vg_handle_large_coords', (1, 1)); p.call('vg_stroke_set_width', (R.choice([.6, 3., 12.]),)); p.call('vg_stroke_set_cap_style', (R.randrange(3), R.randrange(3))); p.call('vg_stroke_set_join_style', (R.randrange(3),))
    for _ in range(R.randrange(2, 8)):
        c = R.choice([0, 0, 1, 2, 2, 5, 6, 10, 11, 16, 17, 18, R.randrange(128), R.randrange(128)]); k = c & 15; unknown = c & 0x60 and k != 9 or k > 11 or c == 16; segments.append(c)
        values += [far(), far()] if unknown else [4.] + [far() for _ in range(4)] if k in (10, 11) else [far() for _ in range(NUMBERS[k])]
    p.put(MATRIX, '9f', *R.choice([IDENTITY, (.9, .3, 4., -.3, 1.1, 13., 0, 0, 1)])); p.call('vg_set_global_matrix', (p.data + MATRIX,)); path(p, segments, values); p.add('vg_get_error'); p.call('vg_handle_large_coords', (0, 0)); reset(p)

def font_versions(p, R):
    """fonts of both versions, with and without a size of their units"""
    font = bytearray(p.m.u.mem_read(p.m.sym[R.choice(['vfont', 'vfont2'])], 52)); font[:4] = struct.pack('<I', R.choice([1, 2])); font[48:52] = struct.pack('<I', R.choice([0, 300, 1000, 2048]))
    at = p.data + 0x3e00; p.m.u.mem_write(at, bytes(font)); p.put(TEXT, '8s', b'AB A\nBA\0'); start(p, 2); p.call('vg_bind_font', (at,)); p.add('vg_get_error'); p.call('vg_set_font_size', (R.choice([9., 14., 20.]),)); p.add('vg_get_ascender_pt')
    p.call('vg_print', (p.paint, p.data + TEXT, 5., 10., 120., 110., 0, 0)); p.add('vg_get_error'); p.call('vg_bind_font', (p.m.sym['vfont'],)); reset(p)

def follow(p, R):
    """something else without setting a blend mode first"""
    k = R.randrange(4)
    if k == 0: p.call('fill_rect', (20, 20, 50, 40, 0x80ff4000))
    if k == 1: p.call('draw_line', (10, 15, 100, 50, 0x8040ff00))
    if k == 2: p.call('fill_triangle', (10, 15, 100, 50, 30, 90, 0x8040ff00))
    if k == 3: p.call('set_blend', (R.choice([0x504, 0x101, 1, 0x501]), 0, 0xffffffff, 0xffffffff))

def beside(p, R):
    """shapes around the border of the target and of a clip rectangle that is there for a while"""
    start(p, R.choice(rules(p)))
    gradient(p, R); p.call('vg_stroke_set_width', (R.choice([1., 6.]),)); p.put(MATRIX, '9f', *R.choice([IDENTITY, IDENTITY, (0., -1., 128., 1., 0., 0., 0, 0, 1), turned(R)]))
    if R.random() < .5: p.call('vg_paint_set_grad_linear', (p.paint, p.grad, 10., 10., 90., 90., 0)); p.call('vg_paint_set_type', (p.paint, R.choice([0, 1])))
    opacity = R.choice([1., .5]); p.call('vg_paint_set_opacity', (p.paint, opacity))
    p.call('set_blend', (0x504, 0, 0xffffffff, 0xffffffff))
    for _ in range(R.randrange(1, 4)):
        if R.random() < .7: p.call('set_clip_temp', (30, 26, 30, 20))
        r, s, gap = R.choice([3., 10., 30.]), R.choice([3., 10.]), R.choice([-20., -3., -1., 0., .5, 1., 1.5, 2., 2.5, 3., 3.5, 5., 9., 40., 200.]); low, high = R.choice([(0, 128), (30, 50)])
        x, y = R.choice([low - r - gap, high + r + gap]), R.choice([64., 40.]); k = R.choice(['circle', 'ellipse', 'rect', 'rounded_rect', 'line', 'ring'])
        if R.random() < .5: x, y, r, s = y, x, s, r
        a = {'circle': (x, y, r), 'ellipse': (x, y, r, s), 'rect': (x - r, y - s, 2 * r, 2 * s), 'rounded_rect': (x - r, y - s, 2 * r, 2 * s, 2., 2.), 'line': (x - r, y - s, x + r, y + s), 'ring': (x, y, r, 20., 250.)}[k]
        p.add('vg_draw_' + k, *a, *(() if k == 'ring' else (R.choice([0, p.data + MATRIX]),)), p.paint); p.add('vg_get_error')
        # after a visible translucent stroke the original draws with the program of its stencil until a mode is set; small matrices make more visible (200, 343, 2454)
        if opacity < 1 and (gap < 12 or low == 30 and gap < 100): p.call('set_blend', (0x504, 0, 0xffffffff, 0xffffffff))
        if R.random() < .5: follow(p, R)
    p.call('set_clip_pop', ()); p.call('set_clip', (0, 0, 128, 128)); reset(p)

def one_after_another(p, R):
    """several shapes near and beyond the limits of the coordinates without a reset in between; what one leaves behind counts for the next"""
    start(p, R.choice(rules(p))); width = R.choice([1., 1., 3., 6., .5, 13.]); corners = [-511., 1535., 0., 128.]
    p.call('vg_stroke_set_width', (width,)); p.call('vg_stroke_set_cap_style', (R.randrange(3), R.randrange(3))); p.call('vg_stroke_set_join_style', (R.randrange(3),)); p.call('vg_handle_large_coords', (R.choice([0, 1, 1, 1]), 1))
    gradient(p, R); p.call('vg_paint_set_grad_linear', (p.paint, p.grad, 10., 10., 90., 90., 0)); p.put(TEXT, '8s', b'AB A\nBA\0'); p.call('vg_bind_font', (p.m.sym['vfont'],))
    matrices = [IDENTITY, IDENTITY, (1., 0, 3., 0, 1., -7., 0, 0, 1.), (.5, 0, 30., 0, .5, 9., 0, 0, 1.), (2., 0, 0, 0, 2., 0, 0, 0, 1.), (0., -1., 128., 1., 0., 0., 0, 0, 1.)]
    edge = lambda: R.choice([R.choice(corners) + R.choice([-1, 1]) * round(R.uniform(0, 2 * width + 9), 1), R.choice([0., 700., -700., 2500.])] + [round(R.uniform(0, 128), 1)] * 4)
    for _ in range(R.randrange(2, 7)):
        k = R.randrange(9)
        if k == 0: p.call('vg_set_fill_rule', (R.choice(rules(p)),))
        if k == 1: p.call('vg_paint_set_type', (p.paint, R.choice([0, 1])))
        if k == 2: p.put(MATRIX + 64, '9f', *R.choice(matrices)); p.call('vg_set_global_matrix', (p.data + MATRIX + 64,))
        if k == 3: p.call('vg_reset_global_matrix', ())
        if k == 4: p.call('vg_handle_large_coords', (R.choice([0, 1, 1]), 1))
        if k == 5: p.call('vg_paint_lock_tran_to_path', (p.paint, R.choice([0, 0, 1])))
        p.put(MATRIX, '9f', *R.choice(matrices)); m = R.choice([0, 0, p.data + MATRIX]); x, y, a, b = edge(), edge(), edge(), edge()
        kind = R.choice('path path rect rounded_rect circle ellipse line ring ring char char print'.split())
        if kind == 'path':
            n = R.randrange(2, 5); path(p, [1] + [2] * n, [x, y, a, b] + [edge() for _ in range(2 * n - 2)])
        elif kind == 'rect': p.add('vg_draw_rect', min(x, a), min(y, b), abs(x - a), abs(y - b), m, p.paint)
        elif kind == 'rounded_rect': p.add('vg_draw_rounded_rect', min(x, a), min(y, b), abs(x - a), abs(y - b), 5., 7., m, p.paint)
        elif kind == 'circle': p.add('vg_draw_circle', x, 64., abs(a - x) + 1, m, p.paint)
        elif kind == 'ellipse': p.add('vg_draw_ellipse', x, y, abs(a - x) + 1, abs(b - y) + 1, m, p.paint)
        elif kind == 'line': p.add('vg_draw_line', x, y, a, b, m, p.paint)
        elif kind == 'ring':
            # the original decides with the matrix of the shape before a ring whether to cut it, and repeats caps of earlier shapes
            p.call('vg_stroke_set_cap_style', (0, 0)) if abs(a - x) > 600 else None
            p.call('vg_reset_global_matrix', ()); path(p, [1, 2], [-90., -90., -95., -95.]); p.add('vg_draw_ring', x, y, abs(a - x) + 1, 20., 250., p.paint)
        else:
            p.call('vg_set_font_size', (R.choice([20., 80.]),))
            if kind == 'char': p.call('vg_print_char', (p.paint, R.choice([65, 66, 32]), x, y, m, 0))
            else: p.call('vg_print', (p.paint, p.data + TEXT, x, y, 120., 110., 0, m))
        p.add('vg_get_error')
    p.call('vg_paint_lock_tran_to_path', (p.paint, 0)); p.call('vg_handle_large_coords', (0, 0)); reset(p)

def given_up(p, R):
    """an arc that ends where it starts: the original gives up the path there, but what it has drawn of an outline by then stays"""
    near = R.random() < .8; c = lambda: round(R.uniform(5, 115) if near else R.uniform(-400, 600), 1); rule = R.choice([0, 0, 0, 1, 2]); start(p, rule, R.choice([0xff40c0ff, 0xff40c0ff, 0x8040c0ff]))
    p.call('vg_stroke_set_width', (R.choice([.5, 1., 1.5, 4., 9., 20.]),)); p.call('vg_stroke_set_cap_style', (R.randrange(3), R.randrange(3))); p.call('vg_stroke_set_join_style', (R.randrange(3),))
    p.call('vg_set_quality', (R.choice([0, 0, 1, 2, 4]),)); p.call('vg_handle_large_coords', (R.randrange(2), 1))
    pattern = [R.uniform(2, 30) for _ in range(2)] if R.random() < .25 and not rule else []   # in areas the original puts gaps into arcs on the STM32U5G9
    if pattern: p.put(0x1700, '2f', *pattern)
    p.call('vg_stroke_set_dash_pattern', (p.data + 0x1700 if pattern else 0, len(pattern)))
    s, v, at = [1], [c(), c()], None
    for _ in range(R.randrange(0, 6)):
        k = R.choice([2, 2, 2, 5, 6, 9, 41, 73, 0, 1]); s.append(k)
        if k: v += [R.uniform(5, 60), R.uniform(5, 60), R.choice([0., 30., 90.])] * (k & 15 == 9) + [c() for _ in range({1: 2, 2: 2, 5: 4, 6: 6, 9: 2}[k & 15])]
    if s[-1]: s.append(R.choice([9, 41, 73, 105])); v += [R.uniform(5, 60), R.uniform(5, 60), R.choice([0., 30., 90.]), *v[-2:]]
    for _ in range(R.randrange(3)): s.append(2); v += [c(), c()]
    p.put(SEGMENTS, '%dB' % len(s), *s); p.put(VALUES, '%df' % len(v), *v); p.call('vg_path_clear', (p.path,)); p.call('vg_path_set_shape', (p.path, len(s), p.data + SEGMENTS, len(v), p.data + VALUES))
    p.put(MATRIX, '9f', *(turned(R) if R.random() < .3 else (1, 0, 0, 0, 1, 0, 0, 0, 1))); p.call('vg_path_set_matrix', (p.path, p.data + MATRIX)); p.add('vg_draw_path', p.path, p.paint)
    p.call('vg_stroke_set_dash_pattern', (0, 0)); p.call('vg_path_set_matrix', (p.path, 0)); p.call('vg_path_clear', (p.path,)); p.call('vg_set_quality', (0,)); p.call('vg_handle_large_coords', (0, 0))

given_up.alone = True   # the next shapes of the original are drawn with what is left of the path

rare.KINDS = [negative, without_width, codes, arcs, flat, mixed_paints, thin_outlines, temporary, no_mask, font_sizes, wrapped, bends,
              corners, styles, perspective, mistakes, slots, cut_codes, font_versions, dots, beside, one_after_another, given_up]
rare.__doc__ = __doc__

if __name__ == '__main__': rare.main()
