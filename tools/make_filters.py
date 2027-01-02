# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""Assembles the programs of the image filters: python tools/make_filters.py writes src/pgx_filter_code.h.

One line per program word, parts separated by ';':
    r3 = A*B + C      colour operation: also A*B - C, B + C, B, max(B, C), min(B, C), swap(A, order), yuv(A), A & B
    r3.a = r2.a       alpha operation, in the same word as one for the colours
    r2 = tex1[r1]     read a texel, for the next word; [pixel] = at the pixel position
    step +x           then move r1: +x, +y, -x, -y (in texels), x/2, xy/2
    out, out2, out[r1]    write the result of this word: to texture 0, 2, or to the position in r1
    keep C1 <= r0     only if this is true (compared as one number of 24 bits)
A: r0..r3. B: rN, rN.a, 1-rN, 1-rN.a, CN, CN.a, r3.rrr, r3.ggg, r3.bbb, r3.gbr, r3.brg, 1, 0. C: rN, CN.
rN.g = ... writes one channel only. A result named o goes only to the output. The model in nemac/isa.py executes the same words."""
import os, re, sys
ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
sys.path.insert(0, ROOT)
from nemac import isa

# name: preloaded register and texture (d = target; pixel = at the pixel position, else at the position from the matrix), then the words
PROGRAMS = {
    # ---------------------------------------------------------------- YUV. The formats of the planes put each value into its own channel
    'yuv_xy2': ('', '''r0 = tex1[r1]; step xy/2
                       r2 = tex2[r1]
                       r3 = tex3[r1]; r0 = r2 + r0
                       r0 = r3 + r0
                       o = yuv(r0); out'''),
    'yuv_x2': ('', '''r0 = tex1[r1]; step x/2
                      r2 = tex2[r1]
                      r3 = tex3[r1]; r0 = r2 + r0
                      r0 = r3 + r0
                      o = yuv(r0); out'''),
    'yuv_same': ('r0 = tex1', '''r2 = tex2[r1]
                                 r3 = tex3[r1]; r0 = r2 + r0
                                 r0 = r3 + r0
                                 o = yuv(r0); out'''),
    'yuv_pairs': ('', '''r0 = tex1[r1]; step xy/2
                         r3 = tex2[r1]
                         r0.r = r3.a
                         r0.g = r3
                         o = yuv(r0); out'''),
    'yuv_packed': ('r0 = tex1', 'o = yuv(r0); out'),
    # ---------------------------------------------------------------- 3 x 3 neighbours: a way round the middle
    'taps3': ('', '''r2 = tex1[r1]; step +x
                     r2 = tex1[r1]; step +x; r3 = r2*C1 + C0
                     r2 = tex1[r1]; r3 = r2*C2 + r3; r3.a = r2.a
                     o = r2*C3 + r3; o.a = r3.a; out'''),
    'edge': ('', '''r2 = tex1[r1]; step +x
                    r2 = tex1[r1]; step +x; r3 = r2*C1 + C0
                    r2 = tex1[r1]; r3.a = r2.a
                    o = r2*C1 - r3; o.a = r3.a; out'''),
    'mean': ('', '''r2 = tex1[r1]; step +x
                    r2 = tex1[r1]; step +y; r3 = r2*C1 + C0
                    r2 = tex1[r1]; step -x; r3 = r2*C1 + r3
                    r2 = tex1[r1]; step -x; r3 = r2*C2 + r3
                    r2 = tex1[r1]; step -y; r3 = r2*C2 + r3
                    r2 = tex1[r1]; step -y; r3 = r2*C2 + r3
                    r2 = tex1[r1]; step +x; r3 = r2*C1 + r3
                    r2 = tex1[r1]; step +x; r3 = r2*C2 + r3
                    r2 = tex1[r1]; r3 = r2*C2 + r3
                    o = r2*C2 + r3; o.a = r2.a; out'''),
    'gauss': ('', '''r2 = tex1[r1]; step +x
                     r2 = tex1[r1]; step +y; r3 = r2*C3 + C0
                     r2 = tex1[r1]; step -x; r3 = r2*C2 + r3
                     r2 = tex1[r1]; step -x; r3 = r2*C1 + r3
                     r2 = tex1[r1]; step -y; r3 = r2*C2 + r3
                     r2 = tex1[r1]; step -y; r3 = r2*C1 + r3
                     r2 = tex1[r1]; step +x; r3 = r2*C2 + r3
                     r2 = tex1[r1]; step +x; r3 = r2*C1 + r3
                     r2 = tex1[r1]; r3 = r2*C2 + r3
                     o = r2*C1 + r3; o.a = r2.a; out'''),
    # middle + (middle - weighted mean) * C0.a, both signs apart as there are no negative values. C1: corners, C2: sides, C3: middle
    'sharpen': ('r0 = tex1', '''r2 = tex1[r1]; step +x; r3 = r0*C3 + C0
                                r2 = tex1[r1]; step +y
                                r2 = tex1[r1]; step -x; r3 = r2*C2 + r3
                                r2 = tex1[r1]; step -x; r3 = r2*C1 + r3
                                r2 = tex1[r1]; step -y; r3 = r2*C2 + r3
                                r2 = tex1[r1]; step -y; r3 = r2*C1 + r3
                                r2 = tex1[r1]; step +x; r3 = r2*C2 + r3
                                r2 = tex1[r1]; step +x; r3 = r2*C1 + r3
                                r2 = tex1[r1]; r3 = r2*C2 + r3
                                r3 = r2*C1 + r3
                                r2 = r0*1 - r3
                                r3 = r3*1 - r0
                                r0 = r2*C0.a + r0
                                r3 = r3*C0.a + C0
                                o = r0*1 - r3; o.a = r0.a; out'''),
    # Each texel holds one of three colours, the others are 0. C1: weight of the corners, C2: of the sides
    'mosaic': ('r0 = tex1', '''r2 = tex1[r1]; step +x
                               r2 = tex1[r1]; step +y
                               r2 = tex1[r1]; step -x; r0 = r2*C2 + r0
                               r2 = tex1[r1]; step -x; r0 = r2*C1 + r0
                               r2 = tex1[r1]; step -y; r0 = r2*C2 + r0
                               r2 = tex1[r1]; step -y; r0 = r2*C1 + r0
                               r2 = tex1[r1]; step +x; r0 = r2*C2 + r0
                               r2 = tex1[r1]; step +x; r0 = r2*C1 + r0
                               r2 = tex1[r1]; r0 = r2*C2 + r0
                               o = r2*C1 + r0; o.a = r0.a; out'''),
    # The middle one of three texels in a row, starting with the first of them
    'median3_x': ('r0 = tex1', '''r2 = tex1[r1]; step +x
                                  r2 = tex1[r1]; step +x
                                  r3 = max(r2, r0); r3.a = r2.a
                                  r0 = min(r2, r0); r2 = tex1[r1]
                                  r3 = min(r2, r3)
                                  o = max(r3, r0); o.a = r3.a; out'''),
    'median3_y': ('r0 = tex1', '''r2 = tex1[r1]; step +y
                                  r2 = tex1[r1]; step +y
                                  r3 = max(r2, r0); r3.a = r2.a
                                  r0 = min(r2, r0); r2 = tex1[r1]
                                  r3 = min(r2, r3)
                                  o = max(r3, r0); o.a = r3.a; out'''),
    # ---------------------------------------------------------------- colours
    'warp': ('r1 = tex2', '''r0 = tex1[r1]
                             o = r0; o.a = r0.a; out'''),
    'threshold': ('r0 = tex1', 'o = C2 + r0; o.a = r0.a; out; keep C1 <= r0'),
    # the parts of a program that multiplies r3 with a whole number: twice the sum, and once more if the next bit is set
    'contrast': ('r2 = tex1', '''r3 = r2*1 - C1
                                 r2 = r3 + r3
                                 r2 = r2 + r2
                                 r2 = r2 + r3
                                 o = r3*C2 + r3; o.a = r2.a; out; last
                                 o = r2*C2 + r2; o.a = r2.a; out'''),
    'matrix': ('r3 = tex1', '''r2 = r3*C1 + C0
                               r3 = r3.gbr
                               r2 = r3*C2 + r2
                               r3 = r3.gbr
                               o = r3*C3 + r2; o.a = r3.a; out'''),
    # r0 = weights of the parts that are subtracted
    'to_ycbcr': ('r3 = tex1', '''r1 = r3*r0 + C0
                                 r2 = r0*1 - r1
                                 r2 = r3*C1 + r2
                                 r3 = r3.brg
                                 r2 = r3*C3 + r2
                                 r1 = r3*r0 + C0
                                 r2 = r2*1 - r1
                                 r3 = r3.brg
                                 o = r3*C2 + r2; o.a = r3.a; out'''),
    # Two conversions with different weights: one for red and blue, one for green
    'from_ycbcr': ('r3 = tex1', '''r2 = r3.gbr
                                   r1 = r2*C1 + C0; r1.a = r3.a
                                   r2 = r2*C2 + C3
                                   r1 = yuv(r1)
                                   r2 = yuv(r2)
                                   r1.g = r2
                                   o = swap(r1, bgra); out'''),
    # Each channel looks up its own value; the bytes of the table are in the order of the exchanged halves of the index
    'table': ('r3 = tex1', '''r1 = r3.rrr
                              r1 = r1 & C0
                              r0 = tex2[r1]; r1 = r3.ggg
                              r1 = r1 & C0
                              r0 = tex2[r1]; r2 = r0*C1 + r2
                              r1 = r3.bbb
                              r1 = r1 & C0
                              r0 = tex2[r1]; r2 = r0*C2 + r2
                              o = r0*C3 + r2; o.a = r3.a; out'''),
    # ---------------------------------------------------------------- one channel per image
    'join': ('r0 = d', '''r0 = r0*C1 + C0; r2 = tex3[r1]
                          r0 = r2*C3 + r0; r3 = tex1[r1]
                          o = r3*C2 + r0; o.a = r0.a; out2'''),
    'split': ('r3 = d', '''o = r3.rrr; o.a = r0.a; out1; go
                           o = r3.ggg; o.a = r0.a; out2; go
                           o = r3.bbb; o.a = r0.a; out3'''),
    'mosaic_1': ('r3 = tex3', 'o = r3*C1 + C0; o.a = r3.a; out[r1]'),
    'mosaic_2': ('r3 = tex3', 'o = r3*C2 + C0; o.a = r3.a; out[r1]'),
    'mosaic_3': ('r3 = tex3', 'o = r3*C3 + C0; o.a = r3.a; out[r1]'),
    # ---------------------------------------------------------------- what the filters of the original library that do not do their job do instead
    # one lookup, with four bits of each of two channels as index
    'old_equalize': ('r3 = tex1', '''r1 = r3 & C1
                                     r0 = tex2[r1]
                                     o = r0; o.a = r3.a; out'''),
    # each step cut to 0..255: red + turned (p - C1) * (1 + C3) - turned (C2 - p) * (1 + C3) - green * C0
    'old_from_ycbcr': ('r0 = tex1[pixel]', '''r2 = r0*1 - C1; r3.a = r0.g
                                       r1 = C2; r2.a = r0.r
                                       r3 = r2*C3 + r2
                                       r3 = r3.brg
                                       r2 = r2.a + r3
                                       r1 = r1*1 - r0
                                       r3 = r1*C3 + r1
                                       r3 = r3.brg
                                       r2 = r2*1 - r3
                                       r1 = r3.a
                                       r3 = 0
                                       r1 = r1*C0 + r3
                                       o = r2*1 - r1; o.a = r0.a; out'''),
    # Sorts the first three texels and puts a fourth one, from another row, between the middle and the upper one. The place is wrong, too
    'old_median': ('r0 = tex1[pixel]', '''r2 = tex1[r1]; step +x
                                          r3 = max(r2, r0)
                                          r0 = min(r2, r0); r2 = tex1[r1]; step y/2
                                          r2 = max(r2, r0)
                                          r0 = min(r2, r3)
                                          r3 = max(r2, r3); r2 = tex1[r1]; step -y
                                          r3 = min(r2, r3)
                                          o = max(r3, r0); o.a = r2.a; out[r1]'''),
    # a + (a - b) + (a - c) + (a - d) + (a - e), each step cut to 0..255: a at the position, b at the pixel, c to the left, e from another row.
    # d is a again, but a step cuts off the fraction of the position, which matters with PGX_FILTER_BL
    'old_sharpen': ('r2 = tex1[pixel]', '''r0 = tex1[r1]; step -x
                                           r3 = r0*1 - r2
                                           r2 = r2*1 - r0
                                           r3 = r3 + r0
                                           r3 = r3*1 - r2; r2 = tex1[r1]
                                           r2 = r0*1 - r2
                                           r3 = r2 + r3; r2 = tex1[r1]; step +x
                                           r2 = r2*1 - r0
                                           r3 = r3*1 - r2; r2 = tex1[r1]
                                           r2 = r0*1 - r2
                                           r3 = r2 + r3; r2 = tex1[r1]; step y/2
                                           r2 = r2*1 - r0
                                           r3 = r3*1 - r2; r2 = tex1[r1]
                                           r2 = r0*1 - r2
                                           r3 = r2 + r3; r2 = tex1[r1]; step -y
                                           r2 = r2*1 - r0
                                           o = r3*1 - r2; o.a = r0.a; out[r1]'''),
    'old_sharpen_16': ('r2 = tex1[pixel]', 'o = r2; o.a = r0.a; out[r1]'),
    'old_mosaic': ('', '''r0 = tex1[r1]; step +x
                          r2 = tex1[r1]; step +x
                          r3 = tex1[r1]; step -x; r0 = r0*C1 + r2; r0.a = r2.a
                          r2 = tex1[r1]; step y/2; r0 = r2*C1 + r0
                          r2 = tex1[r1]; step -y; r0 = r3*C1 + r0
                          o = r2*C1 + r0; o.a = r0.a; out[r1]'''),
    'old_mosaic_16': ('', 'o = r0; o.a = r3.a; out[r1]'),
    'old_mosaic_all': ('', '''r2 = tex1[r1]; step +x
                              r2 = tex1[r1]; step +x; r0 = r2*C2 + r0
                              r2 = tex1[r1]; step +y; r0 = r2*C2 + r0
                              r2 = tex1[r1]; step +y; r0 = r2*C2 + r0
                              r2 = tex1[r1]; step -x; r0 = r2*C2 + r0
                              r2 = tex1[r1]; step -x; r0 = r2*C2 + r0
                              r2 = tex1[r1]; step -y; r0 = r2*C2 + r0
                              r2 = tex1[r1]; step +x; r0 = r2*C2 + r0
                              r2 = tex1[r1]; r0 = r2*C2 + r0
                              o = r2 + r0; o.a = r2.a; out[r1]'''),
}

STEPS = {'+x': 1, '+y': 2, '-x': 3, '-y': 4, 'y/2': 5, 'xy/2': 6, 'x/2': 7}
OTHER = {'r3.rrr': (6, 0), 'r3.ggg': (6, 1), 'r3.bbb': (6, 2), 'r3.gbr': (6, 3), 'r3.brg': (7, 0), '1': (7, 1), '0': (7, 2)}

def reg(s): return int(re.fullmatch(r'r([0-3])', s)[1])
def operand_c(s): return int(s[1]) + 4 * (s[0] == 'C')
def source(s): return int(s[1]) + 16 * (s[0] == 'C')
def operand_b(s):
    if s in OTHER: return OTHER[s]
    m = re.fullmatch(r'(1-r|r|C)([0-3])(\.a)?', s)
    return {'r': 0, '1-r': 2, 'C': 4}[m[1]] + (m[3] is not None), int(m[2])

def colour(s, n):
    '''The fields of the upper half for one expression; n: register for the result'''
    if m := re.fullmatch(r'yuv\((\w+)\)', s): return isa.f2(16, a=source(m[1]), d=n)
    if m := re.fullmatch(r'swap\((\w+), (\w+)\)', s):
        r, g, b, a = ('rgba'.index(c) for c in m[2])
        return isa.f2(0, a=source(m[1]), b=r | g << 2, c=6, x=b | a << 2, d=n)
    if m := re.fullmatch(r'(\w+) & (\w+)', s): return isa.f2(9, a=source(m[1]), b=source(m[2]), d=n)
    if m := re.fullmatch(r'(max|min)\((\S+), (\w+)\)', s): b, c, op, a = m[2], m[3], 6 + (m[1] == 'min'), 'r0'
    elif m := re.fullmatch(r'(\w+)\*(\S+) ([+-]) (\w+)', s): a, b, c, op = m[1], m[2], m[4], 1 if m[3] == '+' else 5
    elif m := re.fullmatch(r'(\S+) \+ (\w+)', s): a, b, c, op = 'r0', m[1], m[2], 3
    else: a, b, c, op = 'r0', s, 'r0', 2
    k, j = operand_b(b)
    return isa.f1(cop=op, cd=n, ca=reg(a), cbm=k, cbr=j, cc=operand_c(c))

def word(line, last):
    '''One line as 64 bits'''
    high, alpha, lo, end = 0, 0, isa.LO_NONE, last
    step = STEPS[re.search(r'step ([^; ]+)', line)[1]] if 'step' in line else 0
    for part in (p.strip() for p in line.split(';')):
        if m := re.fullmatch(r'r([0-3]) = tex([0-3])\[(r[0-3]|pixel)\]', part):
            lo = isa.lo_tex(int(m[2]), int(m[1]), None if m[3] == 'pixel' else reg(m[3]), step)
        elif m := re.fullmatch(r'out([0-3])?(\[r1\])?', part): lo = isa.lo_out(int(m[1] or 0), 1 if m[2] else None)
        elif m := re.fullmatch(r'keep C([0-3]) <= r([0-3])', part): lo = isa.lo_cmp(lo, 4 + int(m[1]), 3, int(m[2]), 0)
        elif m := re.fullmatch(r'o\.a = r([0-3])\.a', part): alpha = isa.f1(aa=int(m[1]))
        elif m := re.fullmatch(r'r([0-3])\.a = r([0-3])\.([rgba])', part):
            alpha = isa.f1(aop=1, ad=int(m[1]), ab=int(m[2]) if m[3] == 'a' else {'b': 8, 'g': 9, 'r': 10}[m[3]])
        elif m := re.fullmatch(r'(o|r([0-3]))(?:\.([rgb]))? = (.*)', part):
            high = colour(m[4], int(m[2] or 0))
            if m[3]: lo |= (7 & ~(1 << 'rgb'.index(m[3]))) << 9
        elif part == 'last': end = True
        elif not re.fullmatch(r'step \S+|go', part): raise ValueError(part)
    return (high | alpha) & ~isa.M32 | lo | (end << 63)

def codeptr(first):
    '''What to read before the first word'''
    if not first: return 'CODE(0)'
    r, t, pixel = re.fullmatch(r'r([0-3]) = (?:tex([0-3])|d)(\[pixel\])?', first).groups()
    return 'CODE_PRELOAD(%s, %d, %s) | CODE(0)' % (t or 0, pixel is not None, r)

if __name__ == '__main__':
    s = '''/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* Written by tools/make_filters.py, which also explains what the programs do. Do not edit. */
#ifndef PGX_FILTER_CODE_H
#define PGX_FILTER_CODE_H
'''
    for name, (first, text) in PROGRAMS.items():
        lines = [x.strip() for x in text.strip().split('\n')]
        words = [word(x, i == len(lines) - 1) for i, x in enumerate(lines)]
        assert len(words) <= (17 if name == 'old_sharpen' else 16), name      # that one is only for 32 words
        s += '\nstatic const pgx_word code_%s[%d] = {\n' % (name, len(words))
        for w, x in zip(words, lines): s += '    { 0x%08xu, 0x%08xu },  /* %s */\n' % (w & isa.M32, w >> 32, x)
        s += '};\n#define START_%s (%s)\n' % (name, codeptr(first))
    s += '\n#endif\n'
    with open(os.path.join(ROOT, 'src', 'pgx_filter_code.h'), 'w', encoding='utf8', newline='\n') as f: f.write(s)
    print(len(PROGRAMS), 'programs')
