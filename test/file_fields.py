# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""Draws TSVG files with every shape, gradient, text, paint and stroke, and every combination of fields left out. The default values have to be
the same as in the original, pixel for pixel.

    python test/file_fields.py ELF_PICOGFX ELF_VENDOR h7s7|u5g9 [FIRST COUNT]"""
import itertools, sys
from unicorn import UcError
from compare import arguments
from direct import Direct
from make_tsvg import B, F, T, U, V, document

FILE = 0x3000
MATRIX = V([.9, .2, 12., -.1, 1.1, 20., 0., 0., 1.])
SHAPES = [(0, {1: 20, 2: 30}), (1, {1: 20, 2: 30, 7: 60, 8: 50, 9: 12, 10: 7}), (2, {3: 15, 4: 20, 5: 100, 6: 90}), (3, {12: 60, 13: 50, 9: 40, 10: 25}),
          (4, {12: 60, 13: 50, 11: 30}), (5, {1: 20, 2: 30})]
STOPS = {8: V([0., .4, 1.]), 9: V([U(0xff0000ff), U(0x8000ff00), U(0xffff4040)])}
GRADIENTS = [{0: F(20), 1: F(30), 2: F(80), 3: F(70), 10: B(1)}, {4: F(60), 5: F(60), 6: F(30), 11: F(45), 10: B(0)}, {0: F(20), 1: F(30), 2: F(80), 3: F(70)},
             {0: F(20), 1: F(30), 2: F(80), 3: F(70), 4: F(60), 5: F(60), 6: F(30), 11: F(45)}]
IDENTITY = [1, 0, 0, 0, 1, 0, 0, 0, 1]

def parts(d):
    for n in range(len(d) + 1):
        for keys in itertools.combinations(d, n): yield {k: d[k] for k in keys}

def drawings():
    """name and drawing"""
    fill, line = {1: T({1: U(0xff40c0ff)})}, {2: T({1: U(0xff40ff60), 3: F(4)})}
    for kind, numbers in SHAPES:
        for part in parts(numbers):
            for end in ({}, {14: MATRIX}, {13: F(0)} if 13 not in numbers else {15: F(0)}):        # the last ones only make the table longer
                for paint in (fill, line): yield 'shape %d with %s' % (kind, sorted({**part, **end})), T({4: T({0: B(kind), **{k: F(v) for k, v in part.items()}, **end}), **paint, 3: B(0)})
    path = T({0: bytes([1, 2, 2, 2, 0]), 1: V([5., 5., 120., 10., 110., 120., 8., 100.]), 3: V([0., 0., 128., 128.])})
    for g in GRADIENTS:
        for part in parts(g):
            for end in ({}, {7: B(2)}, {12: F(0)}):
                yield 'gradient with %s' % sorted({**part, **end}), T({0: path, 1: T({1: U(0xffffffff), 2: T({**part, **STOPS, **end})}), 3: B(0)})

    path = {0: bytes([1, 2, 2, 2, 0]), 1: V([5., 5., 120., 10., 110., 120., 8., 100.]), 2: MATRIX, 3: V([0., 0., 128., 128.])}
    text = {0: F(8), 1: F(60), 2: F(30), 3: b'AB A\0', 4: MATRIX}
    style = {0: B(1), 1: B(2), 2: F(2), 3: V([6., 4.]), 4: U(2), 5: F(3)}
    colours = {1: U(0xff40c0ff), 2: T({0: F(20), 1: F(30), 2: F(80), 3: F(70), 10: B(1), **STOPS}), 3: F(5), 4: F(.5)}
    for part in parts(text):
        for paint in (fill, line): yield 'text with %s' % sorted(part), T({5: T({**part, **({} if part else {5: F(0)})}), **paint, 3: B(0)})
    for part in parts(path):
        if 0 in part and 1 in part: yield 'path with %s' % sorted(part), T({0: T(part), **fill, 3: B(1)})
    for part in parts(style): yield 'stroke with %s' % sorted(part), T({0: T({k: path[k] for k in (0, 1, 3)}), **line, 6: T(part or {6: F(0)})})
    for part in parts(colours):
        for to in (1, 2): yield 'paint with %s' % sorted(part), T({0: T({k: path[k] for k in (0, 1, 3)}), to: T(part or {5: F(0)}), 3: B(1)})
    for part in parts({1: fill[1], 2: line[2], 3: B(1), 6: T(style)}): yield 'drawing with %s' % sorted(part), T({0: T({k: path[k] for k in (0, 1, 3)}), **part})

def main():
    own, vendor, chip, first, count = [*arguments(__doc__, 3)[:3], 0, 1 << 20] if len(sys.argv) < 6 else [*sys.argv[1:4], int(sys.argv[4]), int(sys.argv[5])]
    a = b = None; bad = n = never = 0
    for i, (name, d) in enumerate(drawings()):
        if not first <= i < first + count: continue
        if n % 200 == 0: a, b = Direct(own, chip, True), Direct(vendor, chip, False)
        r = []; n += 1; data = document([d], IDENTITY)
        try:
            for p in (b, a):
                p.begin(); p.call('vg_bind_font', (p.m.sym['vfont'],)); p.m.u.mem_write(p.data + FILE, data); p.call('vg_draw_tsvg', (p.data + FILE,)); r.insert(0, p.end())
        except (UcError, RuntimeError) as e:
            bad += bool(r); never += not r; print('%d: %s: %s: %s' % (i, name, 'picogfx' if r else 'original', str(e)[:70])); a, b = Direct(own, chip, True), Direct(vendor, chip, False); continue
        if r[0] != r[1]:
            bad += 1; k = sum(r[0][0][j:j + 4] != r[1][0][j:j + 4] for j in range(0, 65536, 4))
            print('%d: %s: %d pixels different, errors %x %x, original %x %x' % (i, name, k, *r[0][3:], *r[1][3:]))
    print('%d of %d different, the original fails in %d' % (bad, n, never))
    return bad != 0

if __name__ == '__main__': sys.exit(main())
