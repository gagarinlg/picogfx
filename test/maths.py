# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""Compares the results of the mathematical functions of picogfx and of the vendor library bit by bit.

    python test/maths.py ELF_PICOGFX ELF_VENDOR h7s7|u5g9 COUNT

The programs are those of test/build.sh."""
import os, random, re, struct, sys
from compare import arguments
from fuzz import Program

R = random.Random(5)
f32 = lambda x: struct.unpack('f', struct.pack('f', x))[0]
def u(a, b): return lambda: f32(R.uniform(a, b))
def one_of(*v): return lambda: R.choice(v)
angle, small, side, size = u(-800, 800), u(-3, 3), u(-20, 300), u(0.1, 4)
# name: (arguments, place of the matrix among the integer arguments or None); the matrix starts with random values
SCALAR = {
    'sin': [angle], 'cos': [angle], 'tan': [angle], 'sin_r': [u(-20, 20)], 'cos_r': [u(-20, 20)], 'tan_r': [u(-20, 20)],
    'atan': [u(-9, 9)], 'atan2': [side, side], 'atan2_r': [side, side], 'sqrt': [u(-1, 9000)], 'pow': [size, small],
}
EASE = [a + b for a in ('ez_quad', 'ez_cub', 'ez_circ', 'ez_sin', 'ez_exp', 'ez_elast', 'ez_back', 'ez_bounce', 'ez_quar', 'ez_quin') for b in ('_in', '_out', '_in_out')]
MATRIX = {
    'mat3x3_load_identity': [], 'mat3x3_translate': [side, side], 'mat3x3_scale': [size, size], 'mat3x3_shear': [small, small],
    'mat3x3_rotate': [angle], 'mat3x3_rotate2': [small, small], 'mat3x3_rotate_pivot': [angle, side, side],
    'mat3x3_scale_rotate_pivot': [size, size, angle, side, side], 'mat3x3_adj': [], 'mat3x3_div_scalar': [size], 'mat3x3_invert': [],
    'mat3x3_square_to_quad': [side] * 8,
    'mat4x4_load_identity': [], 'mat4x4_translate': [side] * 3, 'mat4x4_scale': [size] * 3, 'mat4x4_rotate_X': [angle], 'mat4x4_rotate_Y': [angle],
    'mat4x4_rotate_Z': [angle], 'mat4x4_load_perspective': [u(20, 120), size, u(0.1, 2), u(10, 200)], 'mat4x4_load_ortho': [u(-90, 0), u(1, 90), u(-90, 0), u(1, 90), u(-9, 0), u(1, 90)],
    'mat4x4_load_ortho_2d': [u(-90, 0), u(1, 90), u(-90, 0), u(1, 90)], 'mat4x4_look_at_rh': [side] * 9, 'mat4x4_load_perspective_rh': [u(20, 120), size, u(0.1, 2), u(10, 200)],
}

SPECIAL = [0., 1., -1., .5, 1e-3, -1e-3, 1e-5, 1e-20, 360., 90.]
RETURNS = re.compile('invert|quad|win_coords')                 # the others return nothing

def unusual(values):
    """every other time very small, or with zeros and equal numbers, or what is no number"""
    kind = R.randrange(12 if 'HUGE' in os.environ else 11)
    if 'HUGE' not in os.environ: kind += kind > 4
    if kind > 5: return values
    if kind < 3: k = 10 ** R.uniform(-7, 0); values = [f32(v * k) for v in values]
    if kind != 2: values = [f32(R.choice(SPECIAL + values)) if R.random() < .4 else v for v in values]
    return [R.choice([float('nan'), float('inf'), -float('inf'), 1e30]) if R.random() < .1 else v for v in values] if kind == 5 else values

def main():
    own, vendor, chip, count = arguments(__doc__, 4)[:4]
    if not count.isdigit() or int(count) < 1: sys.exit('COUNT must be at least 1')
    libraries = [Program(own, chip, True), Program(vendor, chip, False)]
    place = [p.m.sym['test_mem'] for p in libraries]
    bits = lambda v: struct.pack('<%df' % len(v), *[float('nan') if x != x else x + 0. for x in v])       # the sign of 0 and of what is no number does not matter
    bad = 0

    def compare(name, make):
        nonlocal bad
        names = [('pgx_' if p.own else 'nema_') + name for p in libraries]
        if any(n not in p.m.sym for n, p in zip(names, libraries)):
            print('%-28s missing' % name); bad += 1
            return
        different, worst, first = 0, 0.0, ''
        for _ in range(int(count)):
            args, matrix, both, extra = make(); args, matrix, both = unusual(args), unusual(matrix), unusual(both)
            results = []
            for n, p, at in zip(names, libraries, place):
                p.m.u.mem_write(at, bits(matrix) + bits(both))
                r = p.m.call(n, *[at + x[0] if isinstance(x, tuple) else x for x in extra], fl=args)
                out = struct.unpack('<%df' % (len(matrix) + len(both)), p.m.u.mem_read(at, 4 * (len(matrix) + len(both)))) if matrix else (p.m.fret(),)
                results.append((bits(out), out, r if RETURNS.search(name) else 0))
            if results[0][0] == results[1][0] and results[0][2] == results[1][2]: continue
            different += 1
            worst = max([worst] + [abs(a - b) for a, b in zip(results[0][1], results[1][1]) if a == a and b == b])
            first = first or str((args, results[0][1][:4], results[1][1][:4]))
        bad += different > 0
        if different: print('%-28s %d of %s different, at most %.3g, first: %s' % (name, different, count, worst, first))

    for name, a in SCALAR.items(): compare(name, lambda: ([g() for g in a], [], [], []))
    for name in EASE: compare(name, lambda: ([f32(R.random())], [], [], []))
    for name, a in MATRIX.items():
        n = 9 if '3x3' in name else 16
        compare(name, lambda: ([g() for g in a], [f32(R.uniform(-3, 3)) for _ in range(n)], [], [(0,)]))
    values = lambda n: [f32(R.uniform(-3, 3)) for _ in range(n)]
    compare('mat3x3_mul', lambda: ([], values(9), values(9), [(0,), (36,)]))
    compare('mat4x4_mul', lambda: ([], values(16), values(32), [(0,), (64,), (128,)]))
    compare('mat4x4_mul_vec', lambda: ([], values(16), values(4), [(0,), (64,), (68,), (72,), (76,)]))
    compare('mat4x4_obj_to_win_coords', lambda: ([side(), side(), side(), f32(0.0), f32(1.0)], values(16), values(4), [(0,), 320, 240, (64,), (68,), (72,), (76,)]))
    compare('mat3x3_quad_to_rect', lambda: ([side() for _ in range(8)], [f32(0)] * 9, [], [64, 48, (0,)]))
    compare('mat3x3_mul_vec', lambda: ([], [f32(R.uniform(-3, 3)) for _ in range(9)], [side(), side()], [(0,), (36,), (40,)]))
    compare('mat3x3_mul_vec_affine', lambda: ([], [f32(R.uniform(-3, 3)) for _ in range(9)], [side(), side()], [(0,), (36,), (40,)]))
    print('%d functions with differences' % bad)
    sys.exit(bad != 0)

if __name__ == '__main__': main()
