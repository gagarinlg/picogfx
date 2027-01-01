# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""Front end: a small GLSL ES 1.00 fragment shader subset -> per-channel expression terms.

Values are 8-bit channels in 0..1; every intermediate result is clamped to 0..1.
Sums and products are kept as flat, sorted lists, so the optimizer may reorder them freely.
"""
import math
import re


# not allowed as names: they mean something in the language, or in the C header that is made from the program
RESERVED = set('''attribute auto break case char const continue default discard do double else enum extern false float for goto highp if in inline inout
    int invariant long lowp main mediump out precision register restrict return sampler2D short signed sizeof static struct switch true typedef
    uniform union unsigned varying vec2 vec3 vec4 void volatile while
    alignas alignof and and_eq asm bitand bitor bool catch char8_t char16_t char32_t class co_await co_return co_yield compl concept consteval
    constexpr constinit const_cast decltype delete dynamic_cast explicit export friend mutable namespace new noexcept not not_eq nullptr operator
    or or_eq private protected public reinterpret_cast requires static_assert static_cast template this thread_local throw try typeid typename
    using virtual wchar_t xor xor_eq uint8_t uint32_t int32_t'''.split())
PRAGMAS = {'blend': r'[\w |()+]+', 'sampler': r'\w+\s+[0-3]', 'opaque': '', 'linear': ''}       # name: what may follow


class ShaderError(Exception):
    pass


# ---------------------------------------------------------------- terms
class Terms:
    """Hash-consed expression nodes. A node is a tuple; ids are small ints."""

    def __init__(self):
        self.node, self.ids = [], {}
        self.sigs = {}

    def mk(self, *n):
        i = self.ids.get(n)
        if i is None:
            i = self.ids[n] = len(self.node)
            self.node.append(n)
        return i

    def k(self, v):
        return self.mk('k', max(0, min(255, int(round(v)))))

    def kval(self, t):
        n = self.node[t]
        return n[1] if n[0] == 'k' else None

    def sig(self, t):
        """Structure with the channel erased: keeps r, g, b versions of one expression aligned."""
        if t not in self.sigs:
            n = self.node[t]
            if n[0] in ('u', 'tex', 'co'):
                s = repr(n[:-1])
            elif n[0] == 'yuv':
                s = 'yuv(' + ','.join(map(self.sig, n[2:])) + ')'
            elif n[0] in ('k', 'cov'):
                s = n[0]
            else:
                s = n[0] + '(' + ','.join(self.sig(x) for x in (n[1] if n[0] in ('sum', 'prod', 'min', 'max') else n[1:])
                                          if isinstance(x, int)) + ')'
            self.sigs[t] = s
        return self.sigs[t]

    def _nary(self, kind, items):
        return self.mk(kind, tuple(sorted(items, key=lambda t: (self.sig(t), t))))

    def items(self, kind, t):
        n = self.node[t]
        return n[1] if n[0] == kind else (t,)

    def add(self, a, b):
        ka, kb = self.kval(a), self.kval(b)
        if ka == 0: return b
        if kb == 0: return a
        if ka == 255 or kb == 255: return self.k(255)
        if ka is not None and kb is not None: return self.k(ka + kb)
        return self._nary('sum', self.items('sum', a) + self.items('sum', b))

    def mul(self, a, b):
        ka, kb = self.kval(a), self.kval(b)
        if ka == 0 or kb == 0: return self.k(0)
        if ka == 255: return b
        if kb == 255: return a
        if ka is not None and kb is not None: return self.k(ka * kb / 255)
        return self._nary('prod', self.items('prod', a) + self.items('prod', b))

    def sub(self, a, b):
        ka, kb = self.kval(a), self.kval(b)
        if kb == 0: return a
        if ka == 0 or a == b: return self.k(0)
        if ka == 255: return self.inv(b)
        if ka is not None and kb is not None: return self.k(ka - kb)
        return self.mk('sub', a, b)

    def inv(self, a):
        n = self.node[a]
        if n[0] == 'k': return self.k(255 - n[1])
        if n[0] == 'inv': return n[1]
        return self.mk('inv', a)

    def minmax(self, kind, a, b):
        ka, kb = self.kval(a), self.kval(b)
        if a == b: return a
        if ka is not None and kb is not None: return self.k(min(ka, kb) if kind == 'min' else max(ka, kb))
        lo, hi = (0, 255) if kind == 'min' else (255, 0)      # absorbing, neutral
        if lo in (ka, kb): return self.k(lo)
        if ka == hi: return b
        if kb == hi: return a
        if b in self.items(kind, a): return a
        if a in self.items(kind, b): return b
        return self._nary(kind, (a, b))      # kept as written: the hardware takes two operands

    def children(self, t):
        n = self.node[t]
        if n[0] in ('sum', 'prod', 'min', 'max'): return n[1]
        if n[0] in ('inv', 'sub'): return n[1:]
        if n[0] == 'yuv': return n[2:]
        if n[0] == 'tex' and isinstance(n[2], tuple) and n[2][0] == 'raw': return n[2][1:]
        return ()

    def is_const(self, t, _memo={}):
        n = self.node[t]
        if n[0] in ('k', 'u'): return True
        if n[0] in ('tex', 'co', 'cov'): return False
        return all(self.is_const(c) for c in self.children(t))


# ---------------------------------------------------------------- lexer / parser
TOK = re.compile(r'\s*(?:(\d+\.\d*(?:[eE][-+]?\d+)?|\.\d+(?:[eE][-+]?\d+)?|\d+(?:[eE][-+]?\d+)?)|([A-Za-z_]\w*)|'
                 r'(\+\+|--|[-+*/]=|[<>=!]=|&&|\|\||[-+*/(){}\[\],;.<>=!?:]))')
TYPES = {'float': 1, 'vec2': 2, 'vec3': 3, 'vec4': 4, 'int': 0}
SWZ = {c: i for s in ('rgba', 'xyzw', 'stpq') for i, c in enumerate(s)}


class Num(float):
    """Compile-time number, not limited to 0..1."""


class Int(Num):
    """The same as a whole number: dividing two of them drops the remainder."""


class Scope:
    """Names of a block. What is not found here is looked up in the block around it."""

    def __init__(self, up=None): self.up, self.values, self.types = up, {}, {}

    def find(self, name):
        s = self
        while s and name not in s.values: s = s.up
        return s

    def __contains__(self, name): return self.find(name) is not None

    def __getitem__(self, name): return self.find(name).values[name]

    def declare(self, name, value, ty):                         # ty None: cannot be changed
        self.values[name], self.types[name] = value, ty


NOTHING = object()              # result of "return;"


class Coord:
    def __init__(self, base, dx=0, dy=0):
        self.base, self.dx, self.dy = base, dx, dy


class Neg:
    def __init__(self, v): self.v = v


class Parser:
    def __init__(self, src, terms=None, coverage=False):
        self.T, self.coverage = terms or Terms(), coverage
        self.pragmas = {}
        self.uniforms, self.samplers, self.varyings = {}, {}, {}
        self.discards = []
        self.shapes = set()         # vector values as written: hints for register layout
        self.funcs = {}
        src = re.sub(r'/\*.*?\*/', lambda m: '\n' * m[0].count('\n'), src, flags=re.S)
        if '/*' in re.sub(r'//.*', '', src): raise ShaderError(f"line {re.sub(r'//.*', '', src).split('/*')[0].count(chr(10)) + 1}: this comment does not end")
        lines, used = [], [True]
        opened = []                                            # lines of #ifdef without #endif so far
        for l in src.split('\n'):
            l = l.split('//')[0]
            d = re.match(r'\s*#\s*(\w*)\s*(.*)', l)
            if d and d[1] in ('ifdef', 'ifndef'):               # only GL_ES is defined
                outer = all(used)
                opened.append(len(lines) + 1)
                used.append((d[2].strip() == 'GL_ES') == (d[1] == 'ifdef') if outer else False)
            elif d and d[1] in ('else', 'endif') and len(used) > 1:
                last = used.pop()
                if d[1] == 'endif': opened.pop()
                if d[1] == 'else': used.append(not last)
            elif d and all(used):
                m = re.match(r'nema\b\s*(\w*)\s*(.*)', d[2]) if d[1] == 'pragma' else None
                if m: self.pragma(m[1], m[2].strip(), len(lines) + 1)
                elif d[1] not in ('version', 'pragma', 'extension'):
                    raise ShaderError(f'line {len(lines) + 1}: preprocessor line not supported: {l.strip()}')
            lines.append('' if d or not all(used) else l)
        if len(used) > 1: raise ShaderError(f'line {opened[-1]}: #endif is missing')
        self.toks = []
        for no, l in enumerate(lines, 1):
            p = 0
            while l[p:].strip():
                m = TOK.match(l, p)
                if not m: raise ShaderError(f'line {no}: cannot read "{l[p:].strip()[:20]}"')
                self.toks.append((m[1] or m[2] or m[3], 'n' if m[1] else 'i' if m[2] else 'o', no))
                p = m.end()
        self.toks.append(('<end>', 'e', len(lines)))
        self.p = 0
        self.globals = self.env = Scope()
        self.out = None

    def pragma(self, name, rest, line):
        if name not in PRAGMAS: raise ShaderError(f'line {line}: unknown pragma "{name}", known: {", ".join(PRAGMAS)}')
        if not re.fullmatch(PRAGMAS[name], rest): raise ShaderError(f'line {line}: bad pragma: {name} {rest}')
        if name != 'sampler' and name in self.pragmas: raise ShaderError(f'line {line}: pragma {name} given twice')
        self.pragmas.setdefault(name, []).append(rest)

    # --- helpers
    @property
    def t(self): return self.toks[self.p][0]

    def err(self, m): raise ShaderError(f'line {self.toks[self.p][2]}: {m}')

    def next(self):
        t = self.toks[self.p]
        if t[1] == 'e': self.err('unexpected end of the file')
        self.p += 1
        return t

    def accept(self, *s):
        if self.t in s:
            return self.next()[0]

    def expect(self, s):
        if not self.accept(s): self.err(f'expected "{s}", found "{self.t}"')

    def ident(self):
        t = self.next()
        if t[1] != 'i': self.p -= 1; self.err(f'expected a name, found "{t[0]}"')
        return t[0]

    def declare(self, name):
        if name in RESERVED or name.startswith(('nemac_', 'gl_', '_')) or '__' in name: self.err(f'"{name}" cannot be used as a name')
        if name in self.env.values or name in self.samplers or name in self.funcs: self.err(f'"{name}" is declared twice')

    # --- program
    def parse(self):
        while self.t != '<end>':
            if self.accept('precision'):
                self.next(); self.next(); self.expect(';')
            elif self.t in ('uniform', 'varying'):
                kind = self.next()[0]
                self.accept('lowp', 'mediump', 'highp')
                ty, name = self.ident(), self.ident()
                if kind == 'uniform' and ty not in ('sampler2D', 'float', 'vec3', 'vec4'): self.err(f'uniform type {ty} not supported, only float, vec3, vec4 and sampler2D')
                self.declare(name)
                if name == 'c' and kind == 'uniform': self.err('"c" cannot be used as the name of a uniform: the C function has a parameter with this name')
                self.expect(';')
                if kind == 'varying' and (ty, name) == ('float', 'v_coverage'):
                    if not self.coverage: self.err('v_coverage needs a core with vector unit: --chip u5g9')
                    self.env.declare(name, [self.T.mk('cov')], None)
                elif kind == 'varying':
                    if ty != 'vec2' or name not in ('v_uv', 'v_pos'):
                        self.err('only "varying vec2 v_uv" (transformed) , "varying vec2 v_pos" (pixel) and "varying float v_coverage" (--chip u5g9) exist')
                    self.env.declare(name, Coord(name[2:]), None)
                elif ty == 'sampler2D':
                    self.samplers[name] = None
                else:
                    self.uniforms[name] = ty
                    v = [self.T.mk('u', name, i) for i in range(TYPES[ty])]
                    self.env.declare(name, v, None)
            else:
                const = self.accept('const')
                self.accept('lowp', 'mediump', 'highp')
                ty, name = self.ident(), self.ident()
                if name != 'main' or self.t != '(': self.declare(name)
                if self.t == '(':
                    self.function(ty, name)
                else:
                    self.env.declare(name, self.initial(ty, const), None if const else ty); self.expect(';')
        if 'main' not in self.funcs: self.err('no main()')
        self.bind_samplers()
        _, _, start = self.funcs['main']
        self.p = start
        r = self.block()
        if r not in (None, NOTHING): raise ShaderError('main() cannot return a value')
        if self.out is None: raise ShaderError('gl_FragColor is never written')
        return self

    def bind_samplers(self):
        units = {'dst': 0, 'src': 1, 'mask': 2, 'lut': 3}
        for s in self.pragmas.get('sampler', []):
            m = re.match(r'(\w+)\s+([0-3])$', s)
            if not m or m[1] not in self.samplers: raise ShaderError(f'#pragma nema sampler {s}: needs the name of a sampler2D of this shader and a unit from 0 to 3')
            self.samplers[m[1]] = int(m[2])
        for n in self.samplers:
            if self.samplers[n] is None and n in units and units[n] not in self.samplers.values(): self.samplers[n] = units[n]
        for n in self.samplers:
            if self.samplers[n] is None:
                self.samplers[n] = next((u for u in (1, 2, 3, 0) if u not in self.samplers.values()), None)
                if self.samplers[n] is None: raise ShaderError('more than four samplers')
        if len(set(self.samplers.values())) != len(self.samplers): raise ShaderError('two samplers use the same unit')

    def function(self, ty, name):
        self.expect('(')
        args = []
        while not self.accept(')'):
            if self.accept('void'): continue
            self.accept('in'); self.accept('lowp', 'mediump', 'highp')
            at, an = self.ident(), self.ident()
            args.append((at, an)); self.accept(',')
        start = self.p
        self.expect('{')
        depth = 1
        while depth:
            t = self.next()
            depth += (t[0] == '{') - (t[0] == '}')
        self.funcs[name] = (ty, args, start)

    def call(self, name, vals):
        ty, args, start = self.funcs[name]
        if len(vals) != len(args): self.err(f'{name}() takes {len(args)} arguments')
        self.depth = getattr(self, 'depth', 0) + 1
        if self.depth > 16: self.err('recursion is not possible')
        saved, back = self.env, self.p
        scope = Scope(self.globals)                             # not the names of the caller
        for (t, n), v in zip(args, vals): scope.declare(n, self.convert(v, t), t)
        self.env = scope
        self.p = start
        r = self.block()
        self.env, self.p = saved, back
        self.depth -= 1
        if r is None or r is NOTHING: self.err(f'{name}() does not end with return')
        return self.convert(r, ty)

    def block(self):
        self.expect('{')
        outer, self.env = self.env, Scope(self.env)
        r = None
        while r is None and not self.accept('}'): r = self.statement()
        self.env = outer
        return r

    def initial(self, ty, const):
        if self.accept('='): return self.convert(self.expr(), ty)
        if const: self.err('a constant needs a value')
        return self.convert(Int(0) if ty == 'int' else Num(0), ty)

    def skip_statement(self):
        d = 0
        while True:
            t = self.next()[0]
            d += t in '({' ; d -= t in ')}'
            if d == 0 and t in (';', '}'): return

    def statement(self):
        if self.t == '{': return self.block()
        if self.accept('return'):
            if self.accept(';'): return NOTHING
            v = self.expr(); self.expect(';'); return v
        if self.accept('discard'):
            self.err('discard is only possible as "if (a == b) discard;"')
        if self.accept('if'): return self.if_()
        if self.accept('for'): return self.for_()
        const = self.accept('const'); self.accept('lowp', 'mediump', 'highp')
        if self.t in TYPES and self.toks[self.p + 1][1] == 'i':
            ty = self.next()[0]
            while True:
                name = self.ident()
                self.declare(name)
                self.env.declare(name, self.initial(ty, const), None if const else ty)
                if not self.accept(','): break
            self.expect(';'); return None
        self.assign(); self.expect(';')

    def assign(self):
        name = self.ident()
        scope = self.env.find(name)
        if name != 'gl_FragColor' and not scope: self.err(f'unknown name {name}')
        ty = scope.types[name] if scope else 'vec4'
        if ty is None: self.err(f'{name} cannot be changed')
        sw = None
        if self.accept('.'): sw = self.ident()
        op = self.next()[0]
        old = scope.values[name] if scope else self.out
        if op in ('++', '--'):
            if sw or not isinstance(old, Num): self.err(f'"{op}" works only with numbers known at compile time')
            v = self.number(old, 1, '+' if op == '++' else '-')
        elif op in ('=', '+=', '-=', '*=', '/='):
            v = self.expr()
            if old is None and op != '=': self.err(f'{name} has no value yet')
            if sw is None:
                if op != '=': v = self.binop(op[0], old, v)
            else:
                if isinstance(old, Num): self.err('swizzle on something that is not a vector')
                if old is None: old = [self.T.k(0)] * 4
                idx = self.swz(sw, len(old))
                if len(set(idx)) < len(idx): self.err(f'.{sw} names a channel twice')
                if op != '=': v = self.binop(op[0], [old[i] for i in idx], v)
                v = self.vec(v, len(idx)); old = list(old)
                for i, x in zip(idx, v): old[i] = x
                v = old
        else: self.p -= 1; self.err(f'unexpected "{op}"')
        if scope: scope.values[name] = self.convert(v, ty)
        else: self.out = self.vec(v, 4)

    def if_(self):
        self.expect('(')
        a = self.expr()
        op = self.accept('==', '!=', '<', '<=', '>', '>=')
        if not op: self.err('condition must be a comparison')
        b = self.expr(); self.expect(')')
        if isinstance(a, Num) and isinstance(b, Num):
            c = {'==': a == b, '!=': a != b, '<': a < b, '<=': a <= b, '>': a > b, '>=': a >= b}[op]
            r = None
            if c: r = self.statement()
            else: self.skip_statement()
            if self.accept('else'):
                if c: self.skip_statement()
                else: r = self.statement()
            return r
        braces = self.accept('{')
        if not self.accept('discard'): self.err('the GPU has no branches: only "if (a == b) discard;", mix(), min() and max()')
        self.expect(';')
        if braces: self.expect('}')
        self.discard(a, op, b)

    def discard(self, a, op, b):
        n = max(len(x) if isinstance(x, list) else 1 for x in (a, b))
        if n == 4: self.err('compare .rgb or one channel, not vec4')
        if n == 3:
            if op not in ('==', '!='): self.err('vec3 can only be compared with == and !=')
            A, B = tuple(self.vec(a, 3)), tuple(self.vec(b, 3))
            self.discards.append(('!=' if op == '==' else '==', 'rgb', A, B)); return
        a, b = self.scalar(a), self.scalar(b)
        if op in ('<', '>='):                     # discard a<b: keep b<=a ; discard a>=b: keep a<b
            if op == '<': cond = ('<=', b, a)
            elif self.T.kval(b) == 0: self.err('the constant is 0 in steps of 1/255, so this is always true')
            elif self.T.kval(b): cond = ('<=', a, self.T.k(self.T.kval(b) - 1))
            elif self.T.kval(a) is not None: cond = ('<=', self.T.k(self.T.kval(a) + 1), b)
            else: self.err('discard with ">=" needs a constant; use ">"')
        elif op == '<=':                          # keep a > b
            if self.T.kval(a) == 0: self.err('the constant is 0 in steps of 1/255, so this is always true')
            elif self.T.kval(a): cond = ('<=', b, self.T.k(self.T.kval(a) - 1))
            elif self.T.kval(b) is not None: cond = ('<=', self.T.k(self.T.kval(b) + 1), a)
            else: self.err('discard with "<=" needs a constant; use "<"')
        elif op == '>': cond = ('<=', a, b)
        else: cond = ('!=' if op == '==' else '==', a, b)
        self.discards.append((cond[0], 'a', (cond[1],), (cond[2],)))

    def for_(self):
        self.expect('('); self.expect('int')
        v = self.ident(); self.expect('='); a = self.convert(self.expr(), 'int'); self.expect(';')
        outer, self.env = self.env, Scope(self.env)
        self.declare(v)
        cond = self.p
        while self.next()[0] != ';': pass
        step = self.p
        d = 0
        while not (d == 0 and self.t == ')'): t = self.next()[0]; d += (t == '(') - (t == ')')
        self.next(); body = self.p
        self.env.declare(v, a, 'int'); n = 0; r = None
        while True:
            self.p = cond
            x = self.expr(); op = self.next()[0]; y = self.expr()
            if not (isinstance(x, Num) and isinstance(y, Num)) or op not in ('<', '<=', '>', '>='): self.err('loop bounds must be constant')
            self.p = body
            if not {'<': x < y, '<=': x <= y, '>': x > y, '>=': x >= y}[op]: self.skip_statement(); break
            r = self.statement(); end = self.p
            if r is not None: break
            self.p = step; self.assign(); self.p = end
            n += 1
            if n > 64: self.err('more than 64 loop passes')
        self.env = outer
        return r

    # --- expressions
    def swz(self, s, n):
        if any(c not in SWZ or SWZ[c] >= n for c in s): self.err(f'bad swizzle .{s}')
        return [SWZ[c] for c in s]

    def scalar(self, v):
        if isinstance(v, Num):
            if not 0 <= v <= 1: self.err(f'constant {float(v)} is outside 0..1 here')
            return self.T.k(v * 255)
        if isinstance(v, list) and len(v) == 1: return v[0]
        if isinstance(v, Neg): self.err('negative value: write a - b instead')
        self.err('one value expected')

    def vec(self, v, n):
        if isinstance(v, list) and len(v) == n:
            if n >= 3: self.shapes.add(tuple(v[:3]))
            return v
        if isinstance(v, (Coord, Neg)): self.err('coordinates or negative values cannot be used as colours')
        if isinstance(v, list) and len(v) != 1: self.err(f'vec{n} expected, found vec{len(v)}')
        return [self.scalar(v)] * n

    def convert(self, v, ty):
        if ty not in TYPES: self.err(f'type {ty} not supported')
        if ty == 'int' and not isinstance(v, Int): self.err('int needs a whole number known at compile time')
        if ty != 'int' and isinstance(v, Int): v = Num(v)
        if isinstance(v, Coord) and ty != 'vec2': self.err(f'{ty} expected, found a coordinate')
        if isinstance(v, (Num, Coord)): 
            return self.vec(v, TYPES[ty]) if isinstance(v, Num) and TYPES[ty] > 1 else v
        return self.vec(v, TYPES[ty] or 1)

    def expr(self): return self.sum_()

    def sum_(self):
        v = self.product()
        while self.t in ('+', '-'): op = self.next()[0]; v = self.binop(op, v, self.product())
        return v

    def product(self):
        v = self.unary()
        while self.t in ('*', '/'): op = self.next()[0]; v = self.binop(op, v, self.unary())
        return v

    def unary(self):
        if self.accept('-'):
            v = self.unary()
            return type(v)(-v) if isinstance(v, Num) else Neg(v)
        self.accept('+')
        return self.postfix()

    def number(self, a, b, op):
        """two numbers known at compile time"""
        whole = isinstance(a, Int) and isinstance(b, (Int, int))
        if op == '/' and b == 0: self.err('division by zero')
        v = {'+': lambda: a + b, '-': lambda: a - b, '*': lambda: a * b, '/': lambda: a / b}[op]()
        if not math.isfinite(v): self.err('the number is too large')
        return Int(int(v)) if whole else Num(v)

    def binop(self, op, a, b):
        T = self.T
        if isinstance(a, Num) and isinstance(b, Num): return self.number(a, b, op)
        if isinstance(a, Coord) or isinstance(b, Coord):
            c, o, s = (a, b, 1 if op == '+' else -1) if isinstance(a, Coord) else (b, a, 1)
            if op not in '+-' or not isinstance(o, tuple) or (op == '-' and c is b): self.err('coordinates: only v_uv/v_pos + pixels(x, y)')
            return Coord(c.base, c.dx + s * o[0], c.dy + s * o[1])
        if isinstance(a, Neg):
            if op == '+': return self.binop('-', b, a.v)
            self.err('negative intermediate values do not exist on this GPU')
        if isinstance(b, Neg): return self.binop('-' if op == '+' else '+', a, b.v)
        for x, y, first in ((a, b, True), (b, a, False)):
            if isinstance(x, Num):
                if op == '*' and x > 1:
                    n = int(x); r = y
                    if n > 8: self.err('factor above 8')
                    for _ in range(n - 1): r = self.binop('+', r, y)
                    return self.binop('+', r, self.binop('*', y, Num(x - n))) if x - n > 1e-6 else r
                if op in '+-' and x < 0:
                    if first: self.err('negative constant first: write b - c')
                    return self.binop('-' if op == '+' else '+', a, Num(-x))
        if op == '/':
            if not isinstance(b, Num) or b == 0: self.err('division only by a constant')
            return self.binop('*', a, Num(1 / b))
        n = max(len(x) if isinstance(x, list) else 1 for x in (a, b))
        f = {'+': T.add, '-': T.sub, '*': T.mul}[op]
        return [f(x, y) for x, y in zip(self.vec(a, n), self.vec(b, n))]

    def args(self):
        self.expect('('); r = []
        while not self.accept(')'):
            r.append(self.expr())
            if self.t != ')': self.expect(',')
        return r

    def postfix(self):
        t = self.next()
        if t[1] == 'n':
            v = (Int if t[0].isdigit() else Num)(t[0])
            if not math.isfinite(v): self.err('the number is too large')
        elif t[0] == '(': v = self.expr(); self.expect(')')
        elif t[1] == 'i' and self.t == '(': v = self.builtin(t[0])
        elif t[0] == 'gl_FragColor' and self.out is not None: v = self.out
        elif t[1] == 'i' and t[0] in self.env: v = self.env[t[0]]
        elif t[0] in self.samplers: return t[0]
        else: self.p -= 1; self.err(f'unexpected "{t[0]}"')
        while self.accept('.'):
            if isinstance(v, Coord): self.err('coordinates can only be used to read textures')
            if not isinstance(v, list): self.err('swizzle on something that is not a vector')
            v = [v[i] for i in self.swz(self.ident(), len(v))]
        return v

    def builtin(self, name):
        T, a = self.T, self.args()
        need = lambda n: len(a) == n or self.err(f'{name}() takes {n} arguments')
        wide = lambda: max(len(x) if isinstance(x, list) else 1 for x in a)
        if name in self.funcs and name != 'main': return self.call(name, a)
        if name in ('vec2', 'vec3', 'vec4', 'float', 'int'):
            n = TYPES[name] or 1
            if not a: self.err(f'{name}() needs a value')
            if name in ('int', 'float') and len(a) != 1: self.err(f'{name}() takes one value')
            if name == 'int':
                if not isinstance(a[0], Num): self.err('int() needs a number known at compile time')
                return Int(int(a[0]))
            if name == 'float' and isinstance(a[0], Num): return Num(a[0])
            if len(a) == 1 and (not isinstance(a[0], list) or len(a[0]) == 1): return [self.scalar(a[0])] * n
            v = [x for y in a for x in (y if isinstance(y, list) else [self.scalar(y)])]
            if len(v) < n or (len(a) > 1 and len(v) != n): self.err(f'{name}() needs {n} values')
            return v[:n]
        if name == 'pixels':
            need(2)
            if not all(isinstance(x, Num) and x == int(x) for x in a): self.err('pixels(x, y) needs whole constants')
            return (int(a[0]), int(a[1]))
        if name in ('texture2D', 'textureRaw'):
            need(2)
            if a[0] not in self.samplers if isinstance(a[0], str) else True: self.err('first argument must be a sampler')
            if name == 'texture2D':
                if not isinstance(a[1], Coord): self.err('coordinate must be v_uv or v_pos, optionally + pixels(x, y)')
                key = (a[1].base, a[1].dx, a[1].dy)
            else: key = ('raw', *self.vec(a[1], 4))
            return [T.mk('tex', a[0], key, c) for c in range(4)]
        if name == 'yuv2rgb':
            need(1); v = self.vec(a[0], 4)
            return [T.mk('yuv', c, *v[:3]) for c in range(3)] + [v[3]]
        if name == 'mix':
            need(3); n = max(wide(), 1); x, y, t = (self.vec(q, n) for q in a)
            return [T.add(T.mul(p, T.inv(s)), T.mul(q, s)) for p, q, s in zip(x, y, t)]
        if name in ('min', 'max'):
            need(2)
            if all(isinstance(x, Num) for x in a): return Num(min(a) if name == 'min' else max(a))
            n = wide()
            return [T.minmax(name, p, q) for p, q in zip(self.vec(a[0], n), self.vec(a[1], n))]
        if name == 'clamp':
            need(3)
            if a[1] == 0 and a[2] == 1: return a[0]
            n = wide(); x, lo, hi = (self.vec(q, n) for q in a)
            return [T.minmax('min', T.minmax('max', p, q), r) for p, q, r in zip(x, lo, hi)]
        if name == 'dot':
            need(2); n = wide(); r = T.k(0)
            for p, q in zip(self.vec(a[0], n), self.vec(a[1], n)): r = T.add(r, T.mul(p, q))
            return [r]
        self.err(f'function {name}() not supported')
