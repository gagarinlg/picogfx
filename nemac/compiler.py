# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""GLSL source -> verified Nema program, with C header output."""
import random
import re
from . import isa
from .glsl import Parser, ShaderError
from .opt import Optimizer, JUNK

CODEPTR_BASE = 0x141f0000      # upper half: program address for background pixels, no effect found
# instruction memory in words, and whether r3 starts with the coverage of the pixel (vector unit)
CHIPS = {'h7s7': (16, False), 'u5g9': (32, True)}
TEXSEL = {1: 0, 0: 1, 2: 2, 3: 3}


class Program:
    def __init__(self, name, parser, opt, words, pre, chip='h7s7'):
        self.chip = chip
        self.name, self.p, self.o, self.words, self.pre = name, parser, opt, words, pre
        self.minimal = not opt.cut or len(words) == opt.lower_bound()

    def codeptr(self, addr=0):
        c = CODEPTR_BASE | addr
        if self.pre:
            unit, pos, d = self.pre
            c |= 0x8000 | TEXSEL[unit] << 10 | (0x1000 if pos else 0) | d << 13
        return c

    # --- constants
    def value(self, t, env):
        """Exact value 0..1 of a term. env: uniforms name->tuple, 'tex' (name,key)->tuple"""
        T = self.p.T
        n = T.node[t]
        f = lambda x: self.value(x, env)
        k = n[0]
        if k == 'k': return n[1] / 255
        if k == 'u': return env[n[1]][n[2]]
        if k == 'c': return f(n[1])
        if k == 'cov': return env['cov'] / 255
        if k == 'tex': return env['tex'](n[1], n[2] if n[2][0] != 'raw' else ('raw', *[f(x) for x in n[2][1:]]))[n[3]]
        if k == 'sum': return min(1, sum(map(f, n[1])))
        if k == 'prod':
            r = 1
            for x in n[1]: r *= f(x)
            return r
        if k == 'min': return min(map(f, n[1]))
        if k == 'max': return max(map(f, n[1]))
        if k == 'inv': return 1 - f(n[1])
        if k == 'sub': return max(0, f(n[1]) - f(n[2]))
        if k == 'yuv':
            u, v, y = f(n[2]) * 255 - 128, f(n[3]) * 255 - 128, f(n[4]) * 255
            return min(1, max(0, (y + 2 * u, y - u - v, y + 2 * v)[n[1]] / 255))
        raise KeyError(k)

    def fixed(self, t, uniforms):
        """A constant as the generated C function calculates it: 0..65535, 257 times the 8-bit value."""
        n = self.p.T.node[t]
        f = lambda x: self.fixed(x, uniforms)
        k = n[0]
        if k == 'k': return n[1] * 257
        if k == 'u': return round(255 * uniforms[n[1]][n[2]]) * 257
        if k == 'c': return f(n[1])
        if k == 'inv': return 65535 - f(n[1])
        if k == 'sub': return max(0, f(n[1]) - f(n[2]))
        if k == 'yuv':
            u, v, y = f(n[2]) - 32896, f(n[3]) - 32896, f(n[4])
            return min(65535, max(0, (y + 2 * u, y - u - v, y + 2 * v)[n[1]]))
        r = f(n[1][0])
        for x in n[1][1:]:
            x = f(x)
            r = {'sum': min(65535, r + x), 'prod': (r * x + 32767) // 65535, 'min': min(r, x), 'max': max(r, x)}[k]
        return r

    def constants(self, env):
        r = []
        for i, k in enumerate(self.o.K):
            if i in self.o.offreg:
                dx, dy = self.o.offreg[i]
                r.append((dy * 16 & 0xffff) << 16 | dx * 16 & 0xffff)
            else: r.append(isa.pack([0 if t == JUNK else (self.fixed(t, env) + 128) // 257 for t in k]))
        return r

    # --- check against the bit-exact model
    def verify(self, n=2000, seed=1):
        """Compare with exact arithmetic. Returns (largest, mean) error in 1/255 and discarded pixels."""
        T, rng = self.p.T, random.Random(seed)
        units = {u: s for s, u in self.p.samplers.items()}
        worst, total, cnt, dropped = 0, 0, 0, 0
        edge = lambda: rng.choice((0, 255, 1, 254, 128)) if rng.random() < .3 else rng.randrange(256)
        for i in range(n):
            un = {u: tuple(edge() / 255 for _ in range({'float': 1, 'vec3': 3, 'vec4': 4}[t])) for u, t in self.p.uniforms.items()}
            tx = {}
            keycol = [v for v in un.values() if len(v) >= 3]

            def texel(name, key):
                if (name, key) not in tx:
                    v = [edge() for _ in range(4)]
                    if keycol and rng.random() < .2: v[:3] = [round(x * 255) for x in keycol[0][:3]]
                    tx[name, key] = v
                return tx[name, key]
            base = {'uv': (rng.randrange(20, 40), rng.randrange(20, 40)), 'pos': (rng.randrange(60, 80), rng.randrange(20, 40))}
            C = lambda b, half: base[b][1] * 16 + half << 16 | base[b][0] * 16 + half

            def fetch(unit, c):
                if c is None: c = C('pos', 0)
                x, y = (c & 0xffff) >> 4, c >> 20
                for b, (bx, by) in base.items():
                    if abs(x - bx) < 10 and abs(y - by) < 10 and units[unit] not in self.raw: return isa.pack(texel(units[unit], (b, x - bx, y - by)))
                return isa.pack(texel(units[unit], ('raw', c)))
            env = {**un}
            env['tex'] = lambda name, key: [x / 255 for x in texel(name, key if key[0] != 'raw' else ('raw', isa.pack([round(255 * v) for v in key[1:]])))]
            env['cov'] = rng.randrange(9) if self.coverage else 0
            R = [0, C('uv', 8), 0, env['cov'] * 0x01010101]
            if self.pre: R[self.pre[2]] = fetch(self.pre[0], C('pos', 0) if self.pre[1] else R[1])
            out = isa.run(self.words, R, self.constants(un), fetch, C('pos', 0))
            f = lambda t: round(255 * self.value(t, env))
            keep = True
            for op, lane, a, b in self.o.disc:
                a, b = [f(t) for t in a], [f(t) for t in b]
                keep &= a != b if op == '!=' else a == b if op == '==' else a <= b
            if (out is not None) != keep:
                if all(T.node[t][0] in ('tex', 'u', 'k') for d in self.o.disc for t in (*d[2], *d[3])): raise AssertionError('discard differs')
                continue
            if out is None: dropped += 1; continue
            for got, t in zip(isa.unpack(out), self.o.goal):
                if t is not None:
                    e = abs(got - 255 * self.value(t, env)); worst = max(worst, e); total += e; cnt += 1
        self.error = (worst, total / max(1, cnt), dropped, n)
        return self.error

    @property
    def portable(self):
        """Runs on every known chip."""
        return len(self.words) <= min(n for n, _ in CHIPS.values()) and not self.coverage

    @property
    def coverage(self): return self.p.T.ids.get(('cov',)) in self.o.nodes

    @property
    def raw(self): return {n for n, k in self.o.texs if k[0] == 'raw'}

    # --- output
    def listing(self):
        T = self.p.T
        s = [f'; {self.name}: {len(self.words)} words, ' + ('runs on every known chip' if self.portable else 'only for ' + self.chip) + (', search exhausted: nothing shorter found' if self.minimal else ', search was cut: maybe not the shortest')]
        s.append(f'; CODEPTR 0x{self.codeptr():08x}' + (f'  (r{self.pre[2]} = tex{self.pre[0]}[{"pos" if self.pre[1] else "uv"}] preloaded)' if self.pre else ''))
        for n, u in self.p.samplers.items(): s.append(f'; tex{u} = {n}')
        for i, k in enumerate(self.o.K):
            s.append(f'; C{i} = ' + (f'pixels{self.o.offreg[i]}' if i in self.o.offreg else 'unused' if set(k) <= {JUNK} else
                                     ', '.join('-' if t == JUNK else self.cexpr(t) for t in k)))
        s += [f'{i:2}  {w >> 32:08x}_{w & isa.M32:08x}  {isa.dis(w)}' for i, w in enumerate(self.words)]
        return '\n'.join(s)

    def cexpr(self, t):
        """C expression with a result of 8 bits"""
        n = self.p.T.node[t]
        if n[0] == 'k': return str(n[1])
        if n[0] == 'u': return f'{n[1]}' if self.p.uniforms[n[1]] == 'float' else f'{n[1]}[{n[2]}]'
        if n[0] == 'c': return self.cexpr(n[1])
        return f'nemac_u8({self.cexpr16(t)})'

    def cexpr16(self, t):
        """the same with 16 bits, see fixed()"""
        n = self.p.T.node[t]
        f = self.cexpr16
        if n[0] == 'k': return f'{n[1] * 257}u'
        if n[0] == 'u': return f'nemac_u16({self.cexpr(t)})'
        if n[0] == 'c': return f(n[1])
        if n[0] == 'inv': return f'(65535u - {f(n[1])})'
        if n[0] == 'yuv': return f'nemac_u16_yuv_{"rgb"[n[1]]}({f(n[2])}, {f(n[3])}, {f(n[4])})'
        if n[0] in ('sum', 'prod', 'min', 'max'):
            fn = {'sum': 'nemac_u16_add', 'prod': 'nemac_u16_mul', 'min': 'nemac_u16_min', 'max': 'nemac_u16_max'}[n[0]]
            r = f(n[1][0])
            for x in n[1][1:]: r = f'{fn}({r}, {f(x)})'
            return r
        if n[0] == 'sub': return f'nemac_u16_sub({f(n[1])}, {f(n[2])})'
        raise KeyError(n)

    def header(self):
        n, U = self.name, self.name.upper()
        args = ', '.join(f'uint8_t {u}' if t == 'float' else f'const uint8_t {u}[{t[-1]}]' for u, t in self.p.uniforms.items())
        L = [] if self.portable else [f'#if defined(NEMAC_CHIP_WORDS) && NEMAC_CHIP_WORDS < {CHIPS[self.chip][0]}', f'#error "shader {n} was compiled for {self.chip} and does not run on this chip"', '#endif']
        L += [f'#define {U}_WORDS {len(self.words)}', f'#define {U}_CODEPTR 0x{self.codeptr():08x}u  /* load address 0 */']
        L += [f'#define {U}_TEX_{s.upper()} {u}' for s, u in self.p.samplers.items()]
        for b in self.p.pragmas.get('blend', []): L.append(f'#define {U}_ROP {b}')
        L.append(f'/* {{low, high}} per word, written to registers 0xC8 and 0xCC */\nstatic const uint32_t {n}_code[{len(self.words)}][2] = {{')
        L += [f'  {{0x{w & isa.M32:08x}u, 0x{w >> 32:08x}u}},  /* {isa.dis(w)} */' for w in self.words] + ['};']
        L.append(f'static inline void {n}_constants(uint32_t c[4]{", " + args if args else ""}) {{')
        first = len(L)
        for i, k in enumerate(self.o.K):
            if i in self.o.offreg: L.append(f'  c[{i}] = 0x{self.constants_offset(i):08x}u;'); continue
            q = ['0' if t == JUNK else self.cexpr(t) for t in k]
            if all(x.isdigit() for x in q): L.append(f'  c[{i}] = 0x{isa.pack([int(x) for x in q]):08x}u;')
            else: L.append(f'  c[{i}] = nemac_u8x4({", ".join(q)});')
        body = '\n'.join(L[first:])
        L += [f'  (void){x};' for x in ['c'] * (not self.o.K) + [u for u in self.p.uniforms if not re.search(rf'\b{u}\b', body)]]
        return '\n'.join(L + ['}'])

    def macros(self):
        return re.findall(r'^#define (\w+)', self.header(), re.M)

    def constants_offset(self, i):
        dx, dy = self.o.offreg[i]
        return (dy * 16 & 0xffff) << 16 | dx * 16 & 0xffff


PROLOGUE = '''/* Generated by nemac. Do not edit.
   Define NEMAC_CHIP_WORDS as 16 (STM32H7S7) or 32 (STM32U5G9) to refuse shaders made for the other chip. */
#ifndef {guard}
#define {guard}
#include <stdint.h>
#ifndef NEMAC_HELPERS_3
#define NEMAC_HELPERS_3
/* constants are calculated with 16 bits, 65535 is 1 */
static inline uint32_t nemac_u16(uint32_t a) {{ return a * 257u; }}
static inline uint32_t nemac_u8(uint32_t a) {{ return (a + 128u) / 257u; }}
static inline uint32_t nemac_u16_mul(uint32_t a, uint32_t b) {{ return (a * b + 32767u) / 65535u; }}
static inline uint32_t nemac_u16_add(uint32_t a, uint32_t b) {{ return a + b > 65535u ? 65535u : a + b; }}
static inline uint32_t nemac_u16_sub(uint32_t a, uint32_t b) {{ return a > b ? a - b : 0u; }}
static inline uint32_t nemac_u16_min(uint32_t a, uint32_t b) {{ return a < b ? a : b; }}
static inline uint32_t nemac_u16_max(uint32_t a, uint32_t b) {{ return a > b ? a : b; }}
static inline uint32_t nemac_u16_yuv_r(uint32_t u, uint32_t v, uint32_t y) {{ (void)v; return nemac_u16_sub(nemac_u16_min(y + 2u * u, 131327u), 65792u); }}
static inline uint32_t nemac_u16_yuv_g(uint32_t u, uint32_t v, uint32_t y) {{ return nemac_u16_min(nemac_u16_sub(y + 65792u, u + v), 65535u); }}
static inline uint32_t nemac_u16_yuv_b(uint32_t u, uint32_t v, uint32_t y) {{ (void)u; return nemac_u16_sub(nemac_u16_min(y + 2u * v, 131327u), 65792u); }}
static inline uint32_t nemac_u8x4(uint32_t r, uint32_t g, uint32_t b, uint32_t a) {{ return r | g << 8 | b << 16 | a << 24; }}
#endif
'''


def compile_source(src, name='shader', width=150, seconds=20, max_words=None, chip='h7s7'):
    if chip not in CHIPS: raise ShaderError(f'unknown chip {chip}, known: {", ".join(CHIPS)}')
    max_words = max_words or CHIPS[chip][0]
    try: return build(src, name, width, seconds, max_words, chip)
    except RecursionError: raise ShaderError('the expressions are nested too deeply') from None


def build(src, name, width, seconds, max_words, chip):
    p = Parser(src, coverage=CHIPS[chip][1]).parse()
    goal = list(p.out)
    if 'opaque' in p.pragmas: goal[3] = None
    # The beam search can miss a program that exists, so other search settings are tried before giving up.
    tries = ((1, 4, 2), (1, 999, 2), (1, 1, 2), (2, 2, 4), (1, 4, 0), (5, 4, 2))
    for n, (wide, per_set, align) in enumerate(tries):
        o = Optimizer(p.T, goal, p.discards, p.samplers, width * wide, seconds * (1 + wide) / 2, 'linear' in p.pragmas, max_words, p.shapes, per_set, align)
        try: words, pre, _ = o.search(); break
        except ShaderError:
            if n == len(tries) - 1: raise
    return Program(name, p, o, words, pre, chip)
