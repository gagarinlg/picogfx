# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""Nema pico shader ISA: encoder, disassembler and bit-exact model.

Everything here was measured on an STM32H7S78-DK (GPU ID 0x86362000).
A register is a 32-bit value: r = bits 7..0, g = 15..8, b = 23..16, a = 31..24.
"""
M32 = 0xffffffff
CH = 'rgba'


def unpack(v):
    return [v >> s & 255 for s in (0, 8, 16, 24)]


def pack(b):
    return sum(min(255, max(0, int(x))) << 8 * i for i, x in enumerate(b))


def mul1(a, b):
    """Format 1 multiply."""
    return a * (b + 1) >> 8


def mul2(a, b):
    """Format 2 multiply."""
    return (a + 1) * b >> 8


def clamp(v):
    return max(0, min(255, v))


# ---------------------------------------------------------------- encoding
LO_NONE = 0x000c0000      # low half without texture access, output or compare


def f1(cop=0, cd=0, ca=0, cbm=0, cbr=0, cc=0, aop=0, ad=0, aa=0, ab=0, ac=0, mask=0, lo=LO_NONE, end=0):
    """Format 1 word. cop/aop: colour/alpha op; *d destination; a, b, c operands; mask: protected r,g,b."""
    h = (end << 31 | ad << 26 | cd << 24 | ac << 21 | aa << 19 | cbm << 16 | cbr << 14 | cc << 11 | ca << 9
         | ab << 5 | cop << 2 | aop)
    return h << 32 | lo | mask << 9


def f2(op, a=0, b=0, c=0, x=0, d=0, lo=LO_NONE, end=0):
    """Format 2 word. Sources: 0..3 = r0..r3, 16..19 = C0..C3."""
    return (end << 31 | 1 << 28 | d << 24 | c << 19 | b << 14 | a << 9 | x << 5 | op) << 32 | lo


def lo_tex(unit, dst, reg=None, nxt=0, op=None):
    """Texture read. reg: coordinate register (None = pixel position); nxt: next-coordinate mode."""
    op = (3 if nxt else 1) if op is None else op
    return LO_NONE | op | nxt << 4 | unit << 7 | dst << 27 | (0 if reg is None else 8 | reg << 12)


def lo_out(unit=0, reg=None, atest=0):
    return LO_NONE | 2 | atest << 4 | unit << 7 | (0 if reg is None else 8 | reg << 12)


def lo_cmp(lo, left, op, right, alpha):
    """Add a keep condition: left op right, op 1 '!=', 2 '==', 3 '<='; 0..3 = r, 4..7 = C."""
    return lo & ~(0x3ff << 17) | left << 17 | op << 20 | right << 22 | (1 if alpha else 0) << 25


def f16_byte(h):
    """Immediate of format 2 ops 18/19: half float times 256, truncated, clamped."""
    if h >> 15 & 1:
        return 0
    return int(min(255, (1 + (h & 1023) / 1024) * 2.0 ** ((h >> 10 & 31) - 15) * 256))


def byte_f16(v):
    """Half float whose immediate value is the byte v."""
    if v == 0:
        return 0
    e = v.bit_length() - 1
    return (e - 8 + 15) << 10 | ((v << 10 - e) & 1023)


def f2_imm(v, d, byte=None, lo=LO_NONE, end=0):
    """Load constant byte v into all channels of d (byte=None) or one channel."""
    h = byte_f16(v)
    c = h >> 13 & 7 | (0 if byte is None else byte << 3)
    return f2(18 if byte is None else 19, a=h >> 3 & 31, b=h >> 8 & 31, c=c, x=(h & 7) << 1, d=d, lo=lo, end=end)


# ---------------------------------------------------------------- model
def _src5(s, R, K):
    return K[s & 3] if s >> 2 == 4 else R[s & 3] if s >> 2 == 0 else R[0]


def _format1(h, R, K):
    f = lambda l, n: h >> l & (1 << n) - 1
    r = [unpack(x) for x in R]
    k = [unpack(x) for x in K]
    j, z = f(14, 2), r[3]
    B = {0: r[j][:3], 1: [r[j][3]] * 3, 2: [255 - x for x in r[j][:3]], 3: [255 - r[j][3]] * 3,
         4: k[j][:3], 5: [k[j][3]] * 3,
         6: [[z[0]] * 3, [z[1]] * 3, [z[2]] * 3, [z[1], z[2], z[0]]][j],
         7: [[z[2], z[0], z[1]], [255] * 3, [0] * 3, [0] * 3][j]}[f(16, 3)]
    A, C, op = r[f(9, 2)], (r + k)[f(11, 3)], f(2, 3)
    rgb = [clamp((a, mul1(a, b) + c, b, b + c, a, mul1(a, b) - c, max(b, c), min(b, c))[op]) for a, b, c in zip(A, B, C)]
    n = f(5, 4)
    b = (r[n][3] if n < 4 else 255 - r[n - 4][3] if n < 8 else
         (r[0][2], r[0][1], r[0][0], k[0][3], k[1][3], k[2][3], 255, 0)[n - 8])
    a, c = r[f(19, 2)][3], (r + k)[f(21, 3)][3]
    al = clamp((a, b, mul1(a, b) + c, mul1(b, c))[f(0, 2)])
    return rgb, al


def _format2(h, R, K):
    """Result value, or None for the 20 opcodes without effect."""
    op, x, a, b, c, d = h & 31, h >> 5 & 15, h >> 9 & 31, h >> 14 & 31, h >> 19 & 31, h >> 24 & 3
    A, B, C = _src5(a, R, K), _src5(b, R, K), _src5(c, R, K)
    p, q = unpack(A), unpack(B)
    old = unpack(R[d])
    imm = f16_byte((c & 7) << 13 | b << 8 | a << 3 | x >> 1)
    x_lo, x_hi = (x & 1) | (x >> 2 & 1) << 1, (x >> 1 & 1) | (x >> 3 & 1) << 1   # byte selectors [X2,X0] and [X3,X1]
    bsel = c >> 4 & 1 | (x >> 1 & 1) << 1
    if op == 0 and c == 6:
        return pack([p[b & 3], p[b >> 2 & 3], p[x & 3], p[x >> 2]])
    if op == 1 and c == 5:
        old[x_hi] = p[x_lo]
        return pack(old)
    if op == 4 and c & 7 < 3:
        u, v = p[x_lo], q[bsel]
        old[c >> 3 & 1 | (x >> 3 & 1) << 1] = clamp((u + v, u - v, mul2(u, v))[c & 7])
        return pack(old)
    if op == 8:
        half = lambda s, t: (B if s else A) >> 16 * t & 0xffff
        return half(x >> 3 & 1, x >> 2 & 1) << 16 | half(x >> 1 & 1, x & 1)
    if op == 9:
        return A & B
    if op == 16 and c == 0:
        u, v = p[0] - 128, p[1] - 128
        return pack([p[2] + 2 * u, p[2] - u - v, p[2] + 2 * v, p[3]])
    if op == 16 and c == 1:
        return A & 0xff000000
    if op == 17 and c == 5:
        return A
    if op == 18:
        return imm * 0x01010101
    if op == 19:
        old[c >> 3] = imm
        return pack(old)
    if op == 24 and c & 7 in (0, 1, 2, 7):
        return pack([(u + v, u - v, mul2(u, v), 0, 0, 0, 0, mul2(u, q[bsel]))[c & 7] for u, v in zip(p, q)])
    if op == 25:
        return pack([mul2(u, v) + w for u, v, w in zip(p, q, unpack(C))])
    if op == 28:
        return (A + B & 0xffff) | ((A >> 16) + (B >> 16) & 0xffff) << 16
    return None


def _inserted_byte(h, v):
    """As final word, ops 1, 4 and 19 output the inserted byte on all four channels."""
    op, x, c = h & 31, h >> 5 & 15, h >> 19 & 31
    if op not in (1, 4, 19):
        return v
    i = ((x >> 1 & 1) | (x >> 3 & 1) << 1 if op == 1 else c >> 3 if op == 19 else (c >> 3 & 1) | (x >> 3 & 1) << 1)
    return unpack(v)[i] * 0x01010101


def next_coord(n, c):
    s = lambda v: v - 65536 if v > 32767 else v
    x, y = s(c & 0xfff0), s(c >> 16 & 0xfff0)
    x, y = ((x, y), (x + 16, y), (x, y + 16), (x - 16, y), (x, y - 16), (x, y >> 1), (x >> 1, y >> 1), (x >> 1, y))[n]
    return (y & 0xffff) << 16 | x & 0xffff


def step(w, R, K, fetch, pos):
    """Execute one word. fetch(unit, coord|None) -> texel. Returns (registers, keep pixel, output value)."""
    lo, h = w & M32, w >> 32
    active, tex_op, sub = not lo >> 31, lo & 7, lo >> 4 & 7
    keep = True
    if active:
        op = lo >> 20 & 3
        a, b = (*R, *K)[lo >> 17 & 7], (*R, *K)[lo >> 22 & 7]
        a, b = (a >> 24, b >> 24) if lo >> 25 & 3 else (a & 0xffffff, b & 0xffffff)
        keep = (True, a != b, a == b, a <= b)[op]
        if tex_op == 2 and (sub == 1 and R[0] >> 24 == 255 or sub == 2 and R[0] >> 24 == 0):
            keep = False
    N = list(R)
    d = h >> 24 & 3
    if h >> 28 & 1:
        v = _format2(h, R, K)
        if v is None:
            out = _src5(h >> 9 & 31, R, K) | 0xff000000
        else:
            N[d], out = v, _inserted_byte(h, v)
    else:
        rgb, al = _format1(h, R, K)
        out = pack(rgb + [al])
        if h >> 2 & 3:
            old = unpack(N[d])
            N[d] = pack([o if lo >> 9 + i & 1 else c for i, (o, c) in enumerate(zip(old, rgb))] + [old[3]])
        if h & 3:
            e = h >> 26 & 3
            N[e] = N[e] & 0xffffff | al << 24
    if active and tex_op in (1, 3):
        co = _src5(lo >> 12 & 31, R, K) if lo >> 3 & 1 else None
        if tex_op == 3 and sub:
            N[1] = next_coord(sub, pos if co is None else co)
        if not (tex_op == 1 and R[0] >> 24 in {1: (255,), 2: (0,), 3: (0, 255)}.get(sub, ())):
            N[lo >> 27 & 3] = fetch(lo >> 7 & 3, co)
    return N, keep, out


def run(words, R, K, fetch, pos=0):
    """Run a program for one pixel. Returns the output value, or None if the pixel is discarded."""
    keep = True
    for w in words:
        R, k, out = step(w, R, K, fetch, pos)
        keep = keep and k
        if w >> 63:
            return out if keep and w & 0x80000007 == 2 else None
    raise ValueError('program without end word: this hangs the GPU')


# ---------------------------------------------------------------- disassembler
_R8 = ['r0', 'r1', 'r2', 'r3', 'C0', 'C1', 'C2', 'C3']


def _s5(s):
    return f'C{s & 3}' if s >> 2 == 4 else f'r{s & 3}' if s >> 2 == 0 else 'r0'


def _dis1(h, lo, out):
    f = lambda l, n: h >> l & (1 << n) - 1
    j = f(14, 2)
    B = [f'r{j}.rgb', f'r{j}.a', f'(1-r{j}.rgb)', f'(1-r{j}.a)', f'C{j}.rgb', f'C{j}.a',
         ('r3.rrr', 'r3.ggg', 'r3.bbb', 'r3.gbr')[j], ('r3.brg', '1', '0', '0')[j]][f(16, 3)]
    A, C, op, al = f'r{f(9, 2)}.rgb', _R8[f(11, 3)] + '.rgb', f(2, 3), f(0, 2)
    ce = (A, f'{A}*{B} + {C}', B, f'{B} + {C}', A, f'{A}*{B} - {C}', f'max({B}, {C})', f'min({B}, {C})')[op]
    n = f(5, 4)
    b = ([f'r{i}.a' for i in range(4)] + [f'(1-r{i}.a)' for i in range(4)]
         + ['r0.b', 'r0.g', 'r0.r', 'C0.a', 'C1.a', 'C2.a', '1', '0'])[n]
    a, c = f'r{f(19, 2)}.a', _R8[f(21, 3)] + '.a'
    ae = (a, b, f'{a}*{b} + {c}', f'{b}*{c}')[al]
    if out:
        return [f'out.rgb = {ce}', f'out.a = {ae}']
    s = []
    if op & 3:
        ch = ''.join(x for i, x in enumerate('rgb') if not lo >> 9 + i & 1)
        s.append(f'r{f(24, 2)}.{ch or "-"} = {ce}')
    if al:
        s.append(f'r{f(26, 2)}.a = {ae}')
    return s


def _dis2(h, out):
    op, x, a, b, c = h & 31, h >> 5 & 15, h >> 9 & 31, h >> 14 & 31, h >> 19 & 31
    A, B, C, d = _s5(a), _s5(b), _s5(c), 'out' if out else f'r{h >> 24 & 3}'
    lo2, hi2, bs = CH[(x & 1) | (x >> 2 & 1) << 1], (x >> 1 & 1) | (x >> 3 & 1) << 1, CH[c >> 4 & 1 | (x >> 1 & 1) << 1]
    one = lambda i: 'out.rgba' if out else f'{d}.{CH[i]}'
    imm = f16_byte((c & 7) << 13 | b << 8 | a << 3 | x >> 1)
    if op == 0 and c == 6: return f'{d} = {A}.{CH[b & 3]}{CH[b >> 2 & 3]}{CH[x & 3]}{CH[x >> 2]}'
    if op == 1 and c == 5: return f'{one(hi2)} = {A}.{lo2}'
    if op == 4 and c & 7 < 3: return f'{one(c >> 3 & 1 | (x >> 3 & 1) << 1)} = {A}.{lo2} {"+-*"[c & 7]} {B}.{bs}'
    if op == 8:
        half = lambda s, t: f'{B if s else A}.{"hi" if t else "lo"}'
        return f'{d} = pack16({half(x >> 1 & 1, x & 1)}, {half(x >> 3 & 1, x >> 2 & 1)})'
    if op == 9: return f'{d} = {A} & {B}'
    if op == 16 and c < 2: return f'{d} = {A} & 0xff000000' if c else f'{d} = yuv2rgb({A})'
    if op == 17 and c == 5: return f'{d} = {A}'
    if op == 18: return f'{d} = {imm}/255'
    if op == 19: return f'{one(c >> 3)} = {imm}/255'
    if op == 24 and c & 7 < 3: return f'{d} = {A} {"+-*"[c & 7]} {B}'
    if op == 24 and c & 7 == 7: return f'{d} = {A} * {B}.{bs}'
    if op == 25: return f'{d} = {A}*{B} + {C}'
    if op == 28: return f'{d} = add16({A}, {B})'
    return f'nop2 {op}'


def dis(w):
    lo, h = w & M32, w >> 32
    k, n, unit, active = lo & 7, lo >> 4 & 7, lo >> 7 & 3, not lo >> 31
    out = k == 2 and active
    s = [_dis2(h, out)] if h >> 28 & 1 else _dis1(h, lo, out)
    co = _s5(lo >> 12 & 31) if lo >> 3 & 1 else 'pos'
    if active:
        if k in (1, 3):
            cond = ('', ' unless r0.a==1', ' unless r0.a==0', ' unless r0.a==0|1')[n] if k == 1 and n < 4 else ''
            s.append(f'r{lo >> 27 & 3} = tex{unit}[{co}]{cond}')
            if k == 3 and n:
                s.append('r1 = ' + co + ('', '.x+1', '.y+1', '.x-1', '.y-1', '.y/2', '.xy/2', '.x/2')[n])
        if out:
            s.append(f'write tex{unit}' + (f'[{co}]' if lo >> 3 & 1 else '')
                     + (' unless r0.a==1' if n == 1 else ' unless r0.a==0' if n == 2 else ''))
        if lo >> 20 & 3:
            c = '.a' if lo >> 25 & 3 else '.rgb'
            s.append(f'keep if {_R8[lo >> 17 & 7]}{c} {("", "!=", "==", "<=")[lo >> 20 & 3]} {_R8[lo >> 22 & 7]}{c}')
    if w >> 63:
        s.append('end')
    return '; '.join(s) or 'nop'
