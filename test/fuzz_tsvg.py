# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""Compares random TSVG files: paths, predefined shapes, text, gradients, strokes, dashes and matrices.

    python test/fuzz_tsvg.py ELF_PICOGFX ELF_VENDOR h7s7|u5g9 [FIRST COUNT [missing]]

A file counts as different if more than 20 pixels differ by more than 8 in a channel, or the error codes do. It is then drawn
again on two fresh machines, to tell files that differ on their own from those that need the files before. Files from which the
original library does not return are skipped. With "missing",
fields are left out at random, whose default values then count."""
import random, struct, sys
from compare import arguments
from make_tsvg import B, F, T, U, V, document, paint
from unicorn import UcError
from vg_blend import Vector

VALUES = {2: 2, 3: 1, 4: 1, 5: 4, 6: 6, 7: 2, 8: 4}                 # coordinates of a segment

def thin_out(R, o):
    """without some of the fields that hold a single number"""
    if isinstance(o, T):
        for k in list(o):
            if isinstance(o[k], (B, F, U)) and len(o) > 1 and R.random() < .3: del o[k]
            else: thin_out(R, o[k])
    elif isinstance(o, V):
        for x in o: thin_out(R, x)

def around(segments, data):
    """box of all corners and control points, as files have to have one that contains the path"""
    at, control, points, i = (0, 0), (0, 0), [(0, 0), (128, 128)], 0
    for s in segments:
        n = VALUES.get(s, 2 if s == 1 else 0); v = data[i:i + n]; i += n
        if s == 3: v = [v[0], at[1]]
        if s == 4: v = [at[0], v[0]]
        if s in (7, 8): v = [2 * at[0] - control[0], 2 * at[1] - control[1], *v]
        p = list(zip(v[0::2], v[1::2])); points += p
        if p: at = p[-1]; control = p[-2] if s > 4 else at
    return [float(f(x)) for f in (min, max) for x in zip(*points)]

def make(R, chip, missing=False):
    f = lambda a, b: round(R.uniform(a, b), 1)
    colour = lambda: R.choice([0xff000000, 0xff000000, 0x80000000]) | R.getrandbits(24)
    mode = lambda: B(R.choice([0, 0, 1, 2, 3]))

    def gradient():
        n = R.choice([2, 3])
        stops = {8: V(sorted([0., 1.] + [f(0, 1) for _ in range(n - 2)])), 9: V([U(colour()) for _ in range(n)])}
        if R.random() < .35: return T({4: F(f(0, 120)), 5: F(f(0, 120)), 6: F(f(5, 60)), 11: F(f(5, 60)), 7: mode(), 10: B(0), **stops})
        return T({**{i: F(f(0, 120)) for i in range(4)}, 7: mode(), **({10: B(1)} if R.random() < .7 else {}), **stops})

    def brush(stroke=False):
        return paint(colour() if R.random() < .9 else None, gradient() if R.random() < .3 else None,
                     f(.3, 9) if stroke and R.random() < .8 else None, f(.1, 1) if R.random() < .3 else None)

    def matrix():
        a, s = R.uniform(-.3, .3), R.uniform(.5, 1.5)
        return [s, a, f(-20, 40), -a, s, f(-20, 40), 0, 0, 1]

    def path():
        segments, data = [1], [f(0, 128), f(0, 128)]
        for _ in range(R.randint(2, 6)): s = R.choice([2, 2, 3, 4, 5, 6, 7, 8]); segments.append(s); data += [f(0, 128) for _ in range(VALUES[s])]
        if R.random() < .6: segments.append(0)
        return T({0: bytes(segments), 1: V(data), 3: V(around(segments, data)), **({2: V(matrix())} if R.random() < .3 else {})})

    def shape():
        kind = R.choice([1, 2, 3, 4]); t = T({0: B(kind)})
        if kind == 1:
            t.update({1: F(f(0, 80)), 2: F(f(0, 80)), 7: F(f(5, 60)), 8: F(f(5, 60))})
            for i in (9, 10):
                if R.random() < .5: t[i] = F(f(0, 20))
        if kind == 2: t.update({i: F(f(0, 128)) for i in (3, 4, 5, 6)})
        if kind > 2: t.update({i: F(f(20, 100)) for i in (12, 13)})
        if kind == 3: t.update({i: F(f(3, 40)) for i in (9, 10)})
        if kind == 4: t[11] = F(f(3, 40))
        return t

    drawings = []
    for _ in range(R.randint(1, 4)):
        t, k, both = T(), R.random(), R.random()
        if k < .4: t[0] = path()
        elif k < .9: t[4] = shape()
        else: t[5] = T({0: F(f(0, 60)), 1: F(f(20, 110)), 2: F(R.choice([12., 24., 40.])), 3: R.choice(['A', 'AB', 'A B'])})
        if both < .75: t[1] = brush()
        if both > .5: t[2] = brush(True)
        if R.random() < .4:
            dashes = {3: V([f(1, 12), f(1, 8)]), 4: U(2), 5: F(f(0, 9))} if R.random() < .5 else {}
            t[6] = T({0: B(R.choice([0, 1, 2])), 1: B(R.choice([0, 1, 2])), 2: F(f(1, 8)), **dashes})
        # shapes with this rule: on the STM32H7S7 the original runs a program it has not loaded
        if R.random() < .3: t[3] = B(R.choice([0, 1]) if 0 in t or chip != 'h7s7' else 0)
        drawings.append(t)
    if missing: thin_out(R, V(drawings))
    return document(drawings, matrix() if R.random() < .3 else [1, 0, 0, 0, 1, 0, 0, 0, 1])

def draw(p, data):
    """picture and error codes, or None if the function does not return"""
    m, cl = p.m, p.m.sym['CL']
    p.picture(0x501, 'color', 'path', 'opaque'); p.call('cl_rewind', (cl,)); p.call('cl_bind', (cl,))
    m.u.mem_write(p.target, p.noise); m.u.mem_write(p.data + 0x3000, data); p.call('vg_bind_font', (m.sym['vfont'],)); p.call('vg_stroke_set_dash_pattern', (0, 0)); p.call('vg_get_error')     # the original would still use the one of the last file
    try: m.call(('pgx_' if p.own else 'nema_') + 'vg_draw_tsvg', p.data + 0x3000, limit=15_000_000)
    except (RuntimeError, UcError): return None
    e = p.call('vg_get_error'); p.call('cl_submit', (cl,))
    return bytes(m.u.mem_read(p.target, 65536)), e

def differ(a, b):
    if a is None or b is None: return 0
    n = sum(max(abs(a[0][i + j] - b[0][i + j]) for j in range(4)) > 8 for i in range(0, 65536, 4) if a[0][i:i + 4] != b[0][i:i + 4])
    return n if n > 20 or a[1] == b[1] else -1

def main():
    args = arguments(__doc__, 3); first, count = (int(x) for x in args[3:5]) if len(args) > 4 else (0, 100)
    fresh = lambda: (Vector(args[0], args[2], True), Vector(args[1], args[2], False))
    machines, hangs, own, alone, later = fresh(), 0, 0, [], []
    for k in range(first, first + count):
        data = make(random.Random(k), args[2], 'missing' in args); a, b = (draw(p, data) for p in machines); d = differ(a, b); hangs += b is None; own += a is None
        if 0 <= d <= 20 and a and b: continue
        machines = fresh()
        if d < 0 or d > 20:
            e = differ(*(draw(p, data) for p in machines)); (alone if e < 0 or e > 20 else later).append((k, d)); machines = fresh()
    print('%s: %d files, different alone %s, only after others %s, without end: original %d, picogfx %d' % (args[2], count, alone, later, hangs, own))
    sys.exit(bool(alone or own))

if __name__ == '__main__': main()
