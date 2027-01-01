# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""Compares input that a program should not pass but may: gradients whose stops are missing, outside 0..1 or in the wrong order,
radii near 0, polygons with an odd or negative count, paths without a start, lines without length, text with carriage returns or
broken UTF-8, fonts with kerning and with gaps, conical gradients whose centre lies between two pixels.

    python test/special.py ELF_PICOGFX ELF_VENDOR h7s7|u5g9 [FIRST COUNT [KIND,KIND...]]

The kind wide draws shapes far larger than the picture, wide lines and strong scaling, the kind large paths with large coordinates.

Arguments are random. Up to PIXELS may differ. The test fails if more than 1 % of the pictures of a kind differ in more, 5 % of
the kinds in LIMITS. Left out is what the original draws from leftovers of the drawing before: strokes of a single point, and
what lies in memory behind the stops of an accurate gradient."""
import random, struct, sys
from compare import arguments
from direct import OUT, Direct

NUMBERS = {0: 0, 1: 2, 2: 2, 3: 1, 4: 1, 5: 4, 6: 6, 7: 2, 8: 4}    # of each segment; polygons and polylines have a count
IDENTITY, TURNED = (1, 0, 0, 0, 1, 0, 0, 0, 1), (.9, .3, 4, -.3, 1.1, 13, 0, 0, 1)
SEGMENTS, VALUES, MATRIX, TEXT = 0x3000, 0x3100, 0x5900, 0x5800     # in the data area
RANGES, VRANGES, KERNING, VKERNING, FONT, VFONT, GLYPHS, VGLYPHS = 0x3c00, 0x3c40, 0x3d00, 0x3d80, 0x3e00, 0x3e80, 0x4000, 0x4c00

def number(R, a, b): return round(R.uniform(a, b), 1)

def start(p, rule, colour=0xff40c0ff):
    p.call('vg_set_blend', (0x501,)); p.call('vg_set_fill_rule', (rule,)); p.call('vg_paint_set_type', (p.paint, 0))
    p.call('vg_paint_set_paint_color', (p.paint, colour))

def path(p, R, kind):
    far = 3000. if kind == 'large' else 0.; seg, values = [], []
    if kind == 'large' or kind != 'unstarted' and R.random() < .8: seg.append(1); values += [number(R, 0, 120), number(R, 0, 120)]
    for _ in range(R.randrange(1, 4)):
        k = R.choice([2, 3, 4, 5, 6, 7, 8, 2] if kind == 'unstarted' else [10, 11, 10, 11, 2, 0, 1]); relative = R.choice([0, 16]) if k else 0
        seg.append(k | relative); low, high = (-50, 50) if relative else (-far - 10 if far else 5, 123 + far); n = NUMBERS.get(k)
        if n is None:
            n = 2 * R.randrange(1, 6); values.append(float(R.choice([n - 1, 0, 1, -3]) if kind == 'odd' else n)); n = int(max(0, values[-1])) // 2 * 2
        values += [number(R, low, high) for _ in range(n)]
        if k == 2 and R.random() < .2: seg.append(2); values += [0., 0.] if relative else values[-2:]; seg[-1] |= relative
    style = R.randrange(5); dashed = style == 4
    start(p, [1, 2, 0, 0, 0][style], R.choice([0xff40c0ff, 0x8040c0ff]))
    p.put(SEGMENTS, '%dB' % len(seg), *seg); p.put(VALUES, '%df' % max(1, len(values)), *(values or [0.]))
    p.call('vg_handle_large_coords', (int(far > 0), 1)); p.call('vg_set_quality', (R.randrange(3),))
    p.call('vg_path_set_shape', (p.path, len(seg), p.data + SEGMENTS, len(values), p.data + VALUES))
    p.call('vg_stroke_set_width', (.6 if style == 3 else number(R, 1, 9),)); p.call('vg_stroke_set_join_style', (R.randrange(3),))
    p.call('vg_stroke_set_cap_style', (R.randrange(3), R.randrange(3)))
    p.put(0x3800, '2f', number(R, 3, 9), number(R, 3, 9))
    if dashed: p.call('vg_stroke_set_dash_pattern', (p.data + 0x3800, 2)); p.call('vg_stroke_set_dash_phase', (number(R, -60, 9),))
    p.put(MATRIX, '9f', *(TURNED if seg[0] == 1 and R.random() < .3 else IDENTITY)); p.call('vg_path_set_matrix', (p.path, p.data + MATRIX))
    p.add('vg_draw_path', p.path, p.paint)
    p.call('vg_stroke_set_dash_pattern', (0, 0)); p.call('vg_stroke_set_dash_phase', (0.,)); p.call('vg_handle_large_coords', (0, 0))

def polygons(p, R): path(p, R, 'even')
def odd(p, R): path(p, R, 'odd')
def unstarted(p, R): path(p, R, 'unstarted')
def large(p, R): path(p, R, 'large')

def gradient(p, stops, colours, name='vg_grad_set'):
    """zeros behind the numbers, as the original can read there"""
    n = len(stops); p.put(SEGMENTS, '%df' % (n + 2), *stops, 0, 0); p.put(VALUES, '%df' % (4 * n + 8), *colours, *[0] * 8)
    p.call(name, (p.grad, n, p.data + SEGMENTS, p.data + VALUES))

def stops(p, R):
    n = R.randrange(1, 5); s = [R.choice([-.5, 0, .2, .5, 1, 1.5, 2, number(R, 0, 1), number(R, 0, 1)]) for _ in range(n)]
    if R.random() < .6: s.sort()
    start(p, 1); p.call('vg_paint_set_type', (p.paint, 1))
    gradient(p, s, [R.choice([0, 255, 90, 300, -20]) for _ in range(4 * n)], R.choice(['vg_grad_set', 'vg_grad_set_accurate']))
    p.call('vg_paint_set_grad_linear', (p.paint, p.grad, 5., 5., 120., 100., R.choice([0, 4, 12])))
    p.add('vg_draw_rect', 4., 4., 120., 120., 0, p.paint)

def radii(p, R):
    start(p, R.choice([0, 1])); p.call('vg_paint_set_type', (p.paint, 3)); gradient(p, [0, .5, 1], [255, 0, 0, 255, 0, 255, 0, 128, 0, 0, 255, 255])
    a, b = (R.choice([0., -5., 1e-6, -1e-6, 1e-5, .5, -1e-4, 20.]) for _ in range(2)); mode = R.choice([0, 4, 12])
    if R.random() < .5: p.call('vg_paint_set_grad_radial', (p.paint, p.grad, 50., 50., a, mode))
    else: p.call('vg_paint_set_grad_radial2', (p.paint, p.grad, 50., 50., a, b, mode))
    p.call('vg_stroke_set_width', (6.,)); p.add('vg_draw_circle', 60., 60., 40., 0, p.paint)

def conical(p, R):
    start(p, R.randrange(2)); p.call('vg_paint_set_type', (p.paint, 4)); gradient(p, [0, 1], [255, 0, 0, 255, 0, 0, 255, 255])
    p.call('vg_paint_set_grad_conical', (p.paint, p.grad, number(R, 30, 90), number(R, 30, 90), R.choice([0, 4])))
    p.call('vg_stroke_set_width', (number(R, .5, 9),)); p.put(MATRIX, '9f', *TURNED); m = R.choice([0, p.data + MATRIX])
    kind, args = R.choice([('ellipse', (60., 60., number(R, 10, 50), number(R, 10, 50), m)), ('circle', (60., 60., number(R, 10, 50), m)),
                           ('rounded_rect', (10., 10., 90., 80., number(R, 0, 30), number(R, 0, 30), m)), ('rect', (10., 10., 90., 80., m)),
                           ('line', (10., 10., number(R, 0, 120), 90., m)), ('ring', (60., 60., 50., number(R, 0, 360), number(R, 0, 360)))])
    p.add('vg_draw_' + kind, *args, p.paint)

def words(p, R):
    """text, one half of it broken"""
    if R.random() < .5: t = ''.join(R.choice(['A', 'B', ' ', '\n', '\r', '\r\n', 'AB', '\u00e4', '\u20ac', '\U0001f600', 'x', '7', 'M']) for _ in range(R.randrange(1, 14))).encode()
    else: t = bytes(R.choice(b'AB \n\xc3\xa4\xe2\x82\xac\xf0\x9f\x98\x80\xc0\xc1\xf8\xff\xe4') for _ in range(R.randrange(1, 12))) + b'AAA'
    p.m.u.mem_write(p.data + TEXT, t + bytes(4))

def fonts(p, R):
    """a bitmap font and an outline font of boxes and triangles: kerning, a space with a width of its own, gaps in the table, glyphs without
    a box"""
    d, u = p.data, p.m.u; kerned = [65, 66, 32, 55, 0xe4, 13, 10, 0x24]; glyph, outline, bits = GLYPHS, VGLYPHS, 0; space, missing = R.randrange(1, 12), R.choice([0, 3, 6, 9])
    for i, (a, b) in enumerate([(R.choice([32, 33]), 90), (0xe0, 0xe8), (0x20a8, 0x20b0), (0, 0)]):
        p.put(RANGES + 12 * i, '3I', a, b, d + glyph if b else 0); p.put(VRANGES + 12 * i, '3I', a, b, d + outline if b else 0)
        for c in range(a, b + 1 if b else a):
            k = R.randrange(len(kerned)); n = R.randrange(len(kerned) - k + 1) if R.random() < .6 else 0; advance = space if c == 32 else R.randrange(4, 10)
            width = 0 if c == 32 and R.random() < .7 else 5; round_ = c % 2; box = (0, 0, 600, 700) if R.random() < .5 else (0, 0, 0, 0)
            p.put(glyph, 'IBBbbIB3x', bits, width, advance, R.randrange(-1, 2), -7, k, n); glyph += 16; bits += 7 * width
            p.put(outline, '4IfIBx4h2x', 8 * round_, 6 if round_ else 8, 5 * round_, (4 if round_ else 5) if width else 0, 100. * advance, k, n, *box); outline += 36
    for i, c in enumerate(kerned): p.put(KERNING + 8 * i, 'Ib3x', c, R.randrange(-4, 5)); p.put(VKERNING + 8 * i, 'If', c, R.randrange(-300, 300))
    bitmap = p.target + 0x30000; u.mem_write(bitmap, bytes(R.choice([0, 255, 128, 200]) for _ in range(6000)))
    shapes, segments = p.m.words(p.m.sym['vfont'] + 8)[0], p.m.words(p.m.sym['vfont'] + 16)[0]
    p.put(FONT, 'iiIIIiIIBBBBII', bits, 0, bitmap, bitmap, d + RANGES, bits, bitmap, 0, missing, 10, 8, 8, d + KERNING, 0)
    p.put(VFONT, 'IIIIIIffffIII', 2, d + VRANGES, shapes, 14, segments, 9, 1000, 100 * missing, 800, -200, d + VKERNING, 0, 1000)

def bitmap_text(p, R):
    words(p, R); o = p.data + OUT; text = p.data + TEXT
    if R.random() < .5: fonts(p, random.Random(R.randrange(40))); font = p.data + FONT
    else: font = p.m.call('make_font', R.choice([1, 2, 4, 8]))
    p.call('bind_font', (font,)); p.call('set_blend', (0x501, 0, -1, -1))
    for wrap in (0, 1): p.add('string_get_bbox', text, o + 16 * wrap, o + 16 * wrap + 4, R.choice([0, 50, 128]), wrap)
    p.put(OUT + 40, '2i', R.choice([0, 0, 20]), 0)
    p.call('print_to_position', (text, o + 40, o + 44, 4, 4, R.choice([40, 60, 120]), R.choice([40, 120]), 0xffffffff, R.randrange(64)))

def outline_text(p, R):
    words(p, R); o = p.data + OUT; text = p.data + TEXT; font = p.m.sym['vfont']
    if R.random() < .5: fonts(p, random.Random(R.randrange(40))); font = p.data + VFONT
    start(p, R.choice([0, 1])); p.call('vg_stroke_set_width', (1.5,)); p.put(MATRIX, '9f', *IDENTITY)
    p.call('vg_bind_font', (font,)); p.call('vg_set_font_size', (float(R.randrange(8, 40)),))
    for wrap in (0, 1): p.add('vg_string_get_bbox', text, o + 8 * wrap, o + 8 * wrap + 4, R.choice([0., 50., 128.]), wrap)
    p.call('vg_print', (p.paint, text, 4., 4., R.choice([40., 120.]), R.choice([20., 60., 120.]), R.randrange(64), p.data + MATRIX))
    p.call('vg_stroke_set_width', (40.,))                           # here in the units of the font
    p.call('vg_print_char', (p.paint, R.choice(b'AB $'), 60., 100., p.data + MATRIX, R.randrange(4)))

def wide(p, R):
    """sizes far beyond the picture, wide lines and strong scaling"""
    far = lambda a, b: number(R, a, b) if R.random() < .5 else number(R, a, b * 6); scale = R.choice([1, 1, .1, .3, 3, 7]); turn = R.choice([0, 0, .4])
    p.put(MATRIX, '9f', scale, -turn * scale, number(R, 0, 60), turn * scale, scale, number(R, 0, 60), 0, 0, 1); m = p.data + MATRIX; style = R.randrange(4)
    start(p, [1, 2, 0, 0][style], R.choice([0xff40c0ff, 0x8040c0ff])); p.call('vg_set_quality', (R.randrange(3),))
    p.call('vg_stroke_set_width', (far(10, 40) / R.choice([1, scale]),)); p.call('vg_stroke_set_cap_style', (R.randrange(3), R.randrange(3)))
    p.call('vg_stroke_set_join_style', (R.randrange(3),)); p.call('vg_stroke_set_miter_limit', (float(R.choice([1, 4, 30])),))
    if style == 3: p.put(0x3800, '2f', number(R, 5, 60), number(R, 5, 90)); p.call('vg_stroke_set_dash_pattern', (p.data + 0x3800, 2))
    size = lambda a, b: far(a, b) / scale; x, y = size(-20, 90), size(-20, 90)
    kind, args = R.choice([('ellipse', (x, y, size(5, 90), size(5, 90), m)), ('circle', (x, y, size(5, 90), m)), ('line', (x, y, size(0, 120), size(0, 120), m)),
                           ('rounded_rect', (x, y, size(20, 90), size(20, 90), size(0, 50), size(0, 50), m)), ('rect', (x, y, size(5, 90), size(5, 90), m)),
                           ('ring', (x, y, size(5, 90), number(R, 0, 360), number(R, 0, 360))), ('path', ())])
    if style == 1 and kind not in ('path', 'rect', 'ring', 'line'): p.call('vg_set_fill_rule', (1,))   # undefined there in the original on the STM32H7S7
    if kind != 'path': p.add('vg_draw_' + kind, *args, p.paint)
    else:
        seg, values = [1], [x, y]
        for _ in range(R.randrange(1, 4)): 
            k = R.choice([2, 2, 5, 6, 9]); seg.append(k | (R.choice([0, 32, 64, 96]) if k == 9 else 0))
            values += [size(5, 90), size(5, 90), number(R, 0, 90)] if k == 9 else []; values += [size(-20, 140) for _ in range(NUMBERS.get(k, 2))]
        if R.random() < .4: seg.append(0)
        p.put(SEGMENTS, '%dB' % len(seg), *seg); p.put(VALUES, '%df' % len(values), *values)
        p.call('vg_path_set_shape', (p.path, len(seg), p.data + SEGMENTS, len(values), p.data + VALUES))
        p.call('vg_path_set_matrix', (p.path, m)); p.add('vg_draw_path', p.path, p.paint)
    p.call('vg_stroke_set_dash_pattern', (0, 0)); p.call('vg_stroke_set_miter_limit', (4.,))

KINDS = [polygons, odd, unstarted, wide, large, stops, radii, conical, bitmap_text, outline_text]
PIXELS, LIMITS = 2, {'large': .05, 'outline_text': .05, 'conical': .05}

def main():
    args = arguments(__doc__, 3); first, count = (int(x) for x in args[3:5]) if len(args) > 4 else (0, 40)
    kinds = [{k.__name__: k for k in KINDS}[name] for name in args[5].split(',')] if len(args) > 5 else KINDS
    programs = Direct(args[0], args[2], True), Direct(args[1], args[2], False); bad, few = {}, 0
    for kind in kinds:
        for seed in range(first, first + count):
            r = []
            for p in programs: p.begin(); kind(p, random.Random(seed)); r.append(p.end())
            a, b = r
            if a == b: continue
            pixels = sum(a[0][i:i + 4] != b[0][i:i + 4] for i in range(0, 65536, 4))
            if pixels <= PIXELS and a[1:] == b[1:]: few += 1; continue
            bad.setdefault(kind.__name__, []).append((seed, pixels, *(n for n, x, y in zip(('results', 'memory', 'vg error', 'error'), a[1:], b[1:]) if x != y)))
    for name, l in bad.items(): print('%s: %d of %d different, first' % (name, len(l), count), l[:5])
    print('%s: %d comparisons, %d different, %d more in up to %d pixels' % (args[2], count * len(kinds), sum(map(len, bad.values())), few, PIXELS))
    sys.exit(any(len(l) > LIMITS.get(name, .01) * count for name, l in bad.items()))

if __name__ == '__main__': main()
