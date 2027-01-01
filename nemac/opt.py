# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""Optimizer: finds a short program by searching over register contents.

The state is the symbolic content of the 16 register bytes. Each step tries every useful
compute operation (both formats) together with every useful texture read, so packing,
register allocation and instruction selection are solved together. Breadth-first with a
cap; if the cap was never hit, the result is minimal within the operations modelled here.
"""
import itertools
import time
from collections import Counter
from . import isa
from .glsl import ShaderError

JUNK = -1
NARY = ('sum', 'prod', 'min', 'max')


def wrap_consts(T, t, memo):
    """Fold every constant-only subexpression into one leaf that the CPU computes."""
    if t in memo: return memo[t]
    n = T.node[t]
    if n[0] in ('k', 'u', 'co', 'cov'): r = t
    elif T.is_const(t): r = T.mk('c', t)
    elif n[0] in NARY:
        c = [x for x in n[1] if T.is_const(x)]
        v = [wrap_consts(T, x, memo) for x in n[1] if not T.is_const(x)]
        if len(c) > 1:
            q = c[0]
            for x in c[1:]:
                q = {'sum': T.add, 'prod': T.mul}[n[0]](q, x) if n[0] in ('sum', 'prod') else T.minmax(n[0], q, x)
            c = [q]
        c = [x if T.node[x][0] in ('k', 'u') else T.mk('c', x) for x in c]
        r = T._nary(n[0], c + v)
    elif n[0] == 'inv': r = T.mk('inv', wrap_consts(T, n[1], memo))
    elif n[0] == 'sub': r = T.mk('sub', *(wrap_consts(T, x, memo) for x in n[1:]))
    elif n[0] == 'yuv': r = T.mk('yuv', n[1], *(wrap_consts(T, x, memo) for x in n[2:]))
    elif n[0] == 'tex' and n[2][0] == 'raw': r = T.mk('tex', n[1], ('raw', *(wrap_consts(T, x, memo) for x in n[2][1:])), n[3])
    else: r = t
    memo[t] = r
    return r


class Optimizer:
    def __init__(self, T, goal, discards=(), units=None, width=150, seconds=20, linear=False, max_words=16, shapes=(), per_set=4, align=2):
        self.T, self.width, self.seconds, self.linear, self.max_words = T, width, seconds, linear, max_words
        m = {}
        self.goal = tuple(None if g is None else wrap_consts(T, g, m) for g in goal)
        self.disc = [(op, lane, tuple(wrap_consts(T, x, m) for x in a), tuple(wrap_consts(T, x, m) for x in b)) for op, lane, a, b in discards]
        self.units = units or {}
        self.k0, self.k1 = T.k(0), T.k(255)
        self.cache = {n: {} for n in ('add', 'mul', 'sub', 'inv', 'min', 'max', 'want', 'est', 'rgb', 'al', 'f2', 'cover', 'part')}
        self.per_set, self.align = per_set, align      # beam: layouts kept per set of values; weight of a misplaced group
        self.hints = [tuple(wrap_consts(T, x, m) for x in s) for s in sorted(shapes)]
        self.collect()
        self.alloc()
        split = lambda s: any(T.node[t][0] in ('k', 'u', 'c') for t in s)
        self.moves3 = [tuple(s) for s in self.shape3 if not split(s)]
        self.lone = [(t, T.node[t][1]) for t in self.nodes if T.node[t][0] in ('min', 'max') and ((t,) * 3 in self.shape3 or t in self.shapeA)]
        self.movesA = [t for t in self.shapeA if not split((t,))]

    # --- analysis
    def const(self, t):
        return self.T.node[t][0] in ('k', 'u', 'c')

    def kids(self, t):
        return () if self.const(t) else self.T.children(t)

    def collect(self):
        """All needed nodes, and the value groups that should sit side by side."""
        T = self.T
        self.nodes, self.shape3, self.shapeA, self.shape4 = set(), [], [], []

        def visit(t):
            if t in self.nodes: return
            self.nodes.add(t)
            for c in self.kids(t): visit(c)

        def add(l, x):
            if x not in l: l.append(x)

        def rgb(tr, mulop=False):
            q = [t for t in tr if t is not None]
            if not q: return
            tr = tuple(q[0] if t is None else t for t in tr)
            if tr[0] == tr[1] == tr[2]:
                add(self.shape3, tr)
                rest = across(tr[0])
                if rest is None: add(self.shapeA, tr[0]); scalar(tr[0]); rest = self.kids(tr[0])
                for c in rest: rgb((c, c, c))
                return
            add(self.shape3, tr)
            if any(self.const(t) for t in tr): return
            n = [T.node[t] for t in tr]
            if n[0][0] == n[1][0] == n[2][0] and n[0][0] not in ('tex', 'yuv', 'co', 'cov'):
                k = [self.kids(t) for t in tr]
                if len(k[0]) == len(k[1]) == len(k[2]):
                    for x in zip(*k): rgb(x)
            if n[0][0] == 'yuv': add(self.shape4, (n[0][2], n[0][3], n[0][4], None)); 
            for t in tr:
                if T.node[t][0] == 'tex': raw(t)

        def across(t):
            """Sum over r, g, b of one texel (dot product): keep the three products side by side."""
            if T.node[t][0] != 'sum': return None
            by = {}
            for i in T.node[t][1]:
                for f in T.items('prod', i):
                    if T.node[f][0] == 'tex': by.setdefault(T.node[f][1:3], {})[T.node[f][3]] = i
            groups = [(g[0], g[1], g[2]) for g in by.values() if all(c in g for c in range(3))]
            for h in self.hints:
                tri = [next((i for i in T.node[t][1] if f in T.items('prod', i)), None) for f in h]
                if None not in tri: groups.append(tuple(tri))
            for tri in groups:
                if len(set(tri)) == 3:
                    rgb(tri)
                    return [i for i in T.node[t][1] if i not in tri]
            return None

        def scalar(t):
            add(self.shapeA, t)
            if across(t) is not None: add(self.shape3, (t,) * 3); return
            if self.const(t): return
            raw(t)
            if T.node[t][0] in ('tex', 'co', 'cov'): return
            if T.node[t][0] in ('min', 'max'): rgb_only(t)
            for c in self.kids(t): scalar(c)

        def rgb_only(t):
            for c in self.kids(t): add(self.shape3, (c, c, c))

        def raw(t):
            n = T.node[t]
            if n[0] == 'tex' and n[2][0] == 'raw':
                add(self.shape4, n[2][1:]); rgb(n[2][1:4]); scalar(n[2][4])

        for t in self.goal:
            if t is not None: visit(t)
        rgb(self.goal[:3])
        if self.goal[3] is not None: scalar(self.goal[3])
        add(self.shape4, self.goal)
        for op, lane, a, b in self.disc:
            for t in (*a, *b): visit(t)
            for s in (a, b):
                if lane == 'rgb': rgb(s)
                else: scalar(s[0])
        for s in self.hints:
            if s not in self.shape3 and all(t in self.nodes for t in s) and not any(self.const(t) for t in s): self.shape3.append(s)
        self.big = [(T.node[t][0], Counter(T.node[t][1])) for t in self.nodes if T.node[t][0] in NARY]
        self.texs = {}
        for t in self.nodes:
            n = T.node[t]
            if n[0] == 'tex': self.texs.setdefault((n[1], n[2]), set()).add(n[3])

    def want(self, t):
        c = self.cache['want']
        if t not in c:
            n = self.T.node[t] if t >= 0 else ('junk',)
            r = t in self.nodes
            if not r and n[0] in NARY:
                q = Counter(n[1])
                r = any(k == n[0] and not q - w for k, w in self.big)
            c[t] = r
        return c[t]

    def alloc(self):
        """Constant registers: rgb triples and alpha scalars of constants."""
        T = self.T
        tri, al, splat = [], [], []
        cmpk = {tuple(s) for op, lane, a, b in self.disc if lane == 'rgb' for s in (a, b)}
        for s in self.shape3:
            if all(self.const(t) for t in s) and s not in tri:
                if s[0] == s[1] == s[2] and s not in cmpk:
                    if s[0] not in (self.k0, self.k1): splat.append(s)
                elif s not in ((self.k0,) * 3,): tri.append(s)
        for s in self.shape3:            # single constants inside mixed groups
            if not all(self.const(t) for t in s) and any(self.const(t) for t in s):
                u = tuple(t if self.const(t) else None for t in s)
                if not any(all(x is None or x == y for x, y in zip(u, z)) for z in tri): tri.append(u)
        for t in self.shapeA:
            if self.const(t) and t not in (self.k0, self.k1) and t not in al: al.append(t)
        offs = sorted({k for (u, k) in self.texs if k[0] == 'uv' and (k[1] or k[2])})
        K = [[None] * 4 for _ in range(4)]
        if len(tri) > 4: raise ShaderError(f'{len(tri)} constant colours needed, the GPU has 4 constant registers')
        for i, s in enumerate(tri): K[i][:3] = s
        def home(t):
            n = T.node[t]
            for k in K:
                if n[0] == 'u' and k[3] is None and any(x is not None and T.node[x][:2] == n[:2] for x in k[:3]): return k
            return next((k for k in K if k[3] is None), None)
        rest = []
        for t in al:
            k = home(t)
            if k is None: rest.append(t)
            else: k[3] = t
        for s in splat:
            k = next((k for k in K if k[:3] == [None] * 3 and k[3] == s[0]), None) or next((k for k in K if k[:3] == [None] * 3), None)
            if k: k[:3] = s
            elif s[0] in rest and T.node[s[0]][0] != 'k': raise ShaderError('too many different constants')
        for t in rest:
            if T.node[t][0] != 'k' and not any(t in k for k in K): raise ShaderError('too many different constants')
        self.offreg = {}
        for k in sorted(offs, key=lambda k: abs(k[1]) + abs(k[2])):
            i = next((i for i in range(4) if K[i] == [None] * 4), None)
            if i is None: break
            self.offreg[i] = (k[1], k[2]); K[i] = [JUNK] * 4
        # a zero is the most useful filler
        if not any(k[:3] == [self.k0] * 3 for k in K):
            k = next((k for k in K if k == [None] * 4), None) or next((k for k in K if k[:3] == [None] * 3), None)
            if k: k[:3] = [self.k0] * 3
        k = next((k for k in K if k[:3] == [self.k0] * 3 and k[3] is None), None)
        if k: k[3] = self.k0
        self.K = [tuple(JUNK if t is None else t for t in k) for k in K]
        # splat constants that are only ever factors: C.a as a multiplier reaches them, no copy needed
        other = {x for t in self.nodes if T.node[t][0] not in ('prod', 'k', 'u', 'c') for x in self.kids(t)} | set(self.goal)
        self.factors = {k[3] for k in self.K if k[3] >= 0 and k[3] not in other}

    # --- cached algebra on term ids; JUNK is contagious
    def op2(self, name, a, b):
        if a < 0 or b < 0:
            if name == 'mul' and (a == self.k0 or b == self.k0): return self.k0
            return JUNK
        c = self.cache[name]
        r = c.get((a, b))
        if r is None:
            T = self.T
            r = (T.add(a, b) if name == 'add' else T.mul(a, b) if name == 'mul' else T.sub(a, b) if name == 'sub'
                 else T.minmax(name, a, b))
            c[a, b] = r
        return r

    def inv(self, a):
        if a < 0: return JUNK
        c = self.cache['inv']
        if a not in c: c[a] = self.T.inv(a)
        return c[a]

    # --- operand lists
    def colour(self, S):
        """-> {result triple: encoding} for the format 1 colour unit"""
        hit = self.cache['rgb'].get(S)
        if hit is not None: return hit
        r = [S[4 * i:4 * i + 4] for i in range(4)]
        K, z, k0, k1 = self.K, r[3], self.k0, self.k1
        A = [(i, r[i][:3]) for i in range(4)]
        B = []
        for j in range(4):
            i = [self.inv(x) for x in r[j]]
            B += [(0, j, r[j][:3]), (1, j, (r[j][3],) * 3), (2, j, tuple(i[:3])), (3, j, (i[3],) * 3),
                  (4, j, K[j][:3]), (5, j, (K[j][3],) * 3)]
        B += [(7, 1, (k1,) * 3), (7, 2, (k0,) * 3), (6, 0, (z[0],) * 3), (6, 1, (z[1],) * 3), (6, 2, (z[2],) * 3),
              (6, 3, (z[1], z[2], z[0])), (7, 0, (z[2], z[0], z[1]))]
        seen, B2 = set(), []
        for b in B:
            if b[2] not in seen and b[2] != (JUNK,) * 3: seen.add(b[2]); B2.append(b)
        C, seen = [], set()
        for i, c in enumerate([x[:3] for x in r] + [K[j][:3] for j in range(4)]):
            if c not in seen and c != (JUNK,) * 3: seen.add(c); C.append((i, c))
        out = {}
        want, lanes = self.want, [{k[c] for k in K} | {k0, k1} | self.factors for c in range(3)]

        def put(v, e):
            if v in out: return
            w = [t >= 0 and want(t) and t not in lanes[c] for c, t in enumerate(v)]
            if e[0] == 0 or (not any(w) and v[:3] == self.goal[:3]): w = [t >= 0 for t in v]
            if any(w): out[v] = (e, w)
        for bm, br, b in B2:
            put(b, (2, 0, bm, br, 0))
            for ci, c in C:
                for op, nm in ((3, 'add'), (6, 'max'), (7, 'min')):
                    put(tuple(self.op2(nm, x, y) for x, y in zip(b, c)), (op, 0, bm, br, ci))
        for ai, a in A:
            for bm, br, b in B2:
                p = tuple(self.op2('mul', x, y) for x, y in zip(a, b))
                if p == (JUNK,) * 3: continue
                for ci, c in C:
                    put(tuple(self.op2('add', x, y) for x, y in zip(p, c)), (1, ai, bm, br, ci))
                    put(tuple(self.op2('sub', x, y) for x, y in zip(p, c)), (5, ai, bm, br, ci))
        for ai, a in A: put(a, (0, ai, 0, 0, 0))        # pass-through, only as output
        self.cache['rgb'][S] = out
        return out

    def alpha(self, S):
        hit = self.cache['al'].get(S)
        if hit is not None: return hit
        r = [S[4 * i:4 * i + 4] for i in range(4)]
        K = self.K
        A = [(i, r[i][3]) for i in range(4)]
        B = [(i, r[i][3]) for i in range(4)] + [(4 + i, self.inv(r[i][3])) for i in range(4)]
        B += [(8, r[0][2]), (9, r[0][1]), (10, r[0][0])] + [(11 + i, K[i][3]) for i in range(3)] + [(14, self.k1), (15, self.k0)]
        C = [(i, r[i][3]) for i in range(4)] + [(4 + i, K[i][3]) for i in range(4)]
        out = {}

        lane = {k[3] for k in K} | {self.k0, self.k1}

        def put(v, e):
            if v >= 0 and v not in out and (self.want(v) and v not in lane or v == self.goal[3]): out[v] = e
        for bi, b in B:
            put(b, (1, 0, bi, 0))
            for ci, c in C: put(self.op2('mul', b, c), (3, 0, bi, ci))
            for ai, a in A:
                p = self.op2('mul', a, b)
                if p < 0: continue
                for ci, c in C: put(self.op2('add', p, c), (2, ai, bi, ci))
        for ai, a in A: put(a, (0, ai, 0, 0))
        self.cache['al'][S] = out
        return out

    def format2(self, S, c1, a1):
        """Full-register operations of format 2 that format 1 cannot do in one word."""
        hit = self.cache['f2'].get(S)
        if hit is not None: return hit
        r = [S[4 * i:4 * i + 4] for i in range(4)]
        src = [(i, r[i]) for i in range(4)] + [(16 + i, self.K[i]) for i in range(4)]
        src = [(i, s) for i, s in src if s != (JUNK,) * 4]
        T, out = self.T, {}
        lane = [{v[c] for v in c1} for c in range(3)] + [set(a1)]
        both = {v for v in c1}

        def put(v, e, force=False):
            v = tuple(v)
            if v in out: return
            w = [t >= 0 and self.want(t) for t in v]
            if not any(w): return
            if force or all(w) and not (v[:3] in both and v[3] in a1) or any(x and v[c] not in lane[c] for c, x in enumerate(w)):
                out[v] = e
        for (ai, a), (bi, b) in itertools.product(src, src):
            if ai <= bi:
                s = [self.op2('add', x, y) for x, y in zip(a, b)]
                put(s, (24, ai, bi, 0, 0))
                p = [self.op2('mul', x, y) for x, y in zip(a, b)]
                put(p, (24, ai, bi, 2, 0))
                if any(x >= 0 for x in p):
                    for ci, c in src: put([self.op2('add', x, y) for x, y in zip(p, c)], (25, ai, bi, ci, 0))
            put([self.op2('sub', x, y) for x, y in zip(a, b)], (24, ai, bi, 1, 0))
            for ch in range(4):
                if b[ch] >= 0 and b[ch] != self.k0:
                    put([self.op2('mul', x, b[ch]) for x in a], (24, ai, bi, 7 | (ch & 1) << 4, (ch >> 1) << 1))
        for ai, a in src:
            for g in [g for g in self.shape4 if None not in g] + [(*s, a[3]) for s in self.shape3] + [(*s, None) for s in self.shape3]:
                if any(g[c] is not None and g[c] not in a for c in range(4)): continue
                ix = [3 if g[c] is None else (c if a[c] == g[c] else a.index(g[c])) for c in range(4)]
                v = [a[i] for i in ix]
                if v != list(a): put(v, (0, ai, ix[0] | ix[1] << 2, 6, ix[2] | ix[3] << 2))
            y = [T.ids.get(('yuv', c, *a[:3])) for c in range(3)]
            if None not in y: put([*y, a[3]], (16, ai, 0, 0, 0))
            for bi, off in self.offreg.items():
                n = T.node[a[0]] if a[0] >= 0 else ('',)
                if n[0] == 'co' and n[1] == 'uv' and all(x >= 0 and T.node[x][:4] == n[:4] and T.node[x][4] == c for c, x in enumerate(a)):
                    v = tuple(T.mk('co', 'uv', n[2] + off[0], n[3] + off[1], c) for c in range(4))
                    if ('uv', n[2] + off[0], n[3] + off[1]) in {k for _, k in self.texs}: out[v] = (28, ai, 16 + bi, 0, 0)
        for t in self.shapeA:
            if T.node[t][0] == 'k' and t not in (self.k0, self.k1) and not any(t in k for k in self.K): out[(t,) * 4] = ('imm', T.node[t][1])
        for s in self.shape3:
            t = s[0]
            if s == (t,) * 3 and T.node[t][0] == 'k' and t not in (self.k0, self.k1) and not any(t in k for k in self.K): out[(t,) * 4] = ('imm', T.node[t][1])
        self.cache['f2'][S] = out
        return out

    def bytes2(self, S):
        """Single-byte operations of format 2, only for the alpha lane: (term, encoding without destination)."""
        src = [(i, S[4 * i:4 * i + 4]) for i in range(4)] + [(16 + i, self.K[i]) for i in range(4)]
        at = {}
        for i, s in src:
            for c, t in enumerate(s):
                if t >= 0: at.setdefault(t, (i, c))
        T, out = self.T, []
        have = {S[3], S[7], S[11], S[15]}
        for t in self.shapeA:
            if t in have or self.const(t): continue
            if t in at:
                i, c = at[t]
                out.append((t, isa.f2(1, a=i, c=5, x=(c & 1) | (c >> 1) << 2 | 1 << 1 | 1 << 3)))
                continue
            n = T.node[t]
            pair = None
            if n[0] == 'sub': pair = (1, n[1], n[2])
            elif n[0] == 'inv': pair = (1, self.k1, n[1])
            elif n[0] in ('sum', 'prod') and len(n[1]) == 2: pair = (0 if n[0] == 'sum' else 2, *n[1])
            if pair and pair[1] in at and pair[2] in at:
                (i, c), (j, e) = at[pair[1]], at[pair[2]]
                out.append((t, isa.f2(4, a=i, b=j, c=pair[0] | 1 << 3 | (e & 1) << 4, x=(c & 1) | (e >> 1) << 1 | (c >> 1) << 2 | 1 << 3)))
        return out

    def part(self, p, t):
        c = self.cache['part']
        if (p, t) not in c: c[p, t] = not Counter(self.T.node[p][1]) - Counter(self.T.node[t][1])
        return c[p, t]

    def canon(self, S, used):
        """Forget register bytes that the rest of the program does not need."""
        return tuple(t if t in used else JUNK for t in S)

    # --- cost estimate
    def coords(self, S):
        r = set()
        for i in range(4):
            q = S[4 * i:4 * i + 4]
            if q[0] >= 0:
                n = self.T.node[q[0]]
                if n[0] == 'co' and all(x >= 0 and self.T.node[x][:4] == n[:4] and self.T.node[x][4] == c for c, x in enumerate(q)):
                    r.add((i, n[1:4]))
        return r

    def estimate(self, S):
        """(words still needed, tie-breaker), or None when the goal became unreachable"""
        key = frozenset(S)
        hit = self.cache['est'].get(key, 0)
        if hit != 0: return hit
        T, present = self.T, set(t for t in S if t >= 0)
        co = self.coords(S)
        cand = {}
        for p in sorted(present):
            if T.node[p][0] in ('sum', 'prod'): cand.setdefault(T.node[p][0], []).append(p)
        used, here = set(), {c[1] for c in co}
        bases = {c[0] for _, c in co}
        depth, ops, miss, state = {}, {}, set(), [True]

        def ready(t):
            return t in present or self.const(t)

        def cover(t):
            """pieces of a sum or product: present partial results first, then single items"""
            kind, items = T.node[t]
            sub = tuple(p for p in cand.get(kind, ()) if self.part(p, t))
            key = t, sub
            hit = self.cache['cover'].get(key)
            if hit is None:
                left, hit = list(items), []
                for p in sorted(sub, key=lambda p: (-len(T.node[p][1]), p)):
                    while True:
                        rest = list(left)
                        try:
                            for x in T.node[p][1]: rest.remove(x)
                        except ValueError: break
                        left = rest; hit.append(p)
                hit += left
                self.cache['cover'][key] = hit
            return hit

        def go(t):
            """returns depth; fills ops with the operation count below t"""
            if ready(t): ops[t] = 0; used.add(t); return 0
            if t in depth: return depth[t]
            n = T.node[t]
            if n[0] == 'tex':
                miss.add((n[1], n[2])); ops[t] = 0; d = 1
                k = n[2]
                if k[0] == 'raw': d = 1 + max(go(x) for x in k[1:])
                else:
                    if k != ('pos', 0, 0) and k not in here: d = 2; ops['co'] = ops.get('co', 0) + 1
                    if k[0] == 'uv' and 'uv' not in bases: state[0] = False
            elif n[0] in ('co', 'cov'): state[0] = False; ops[t] = 0; d = 9
            elif n[0] == 'inv':
                d = go(n[1]); ops[t] = ops[n[1]]
            elif n[0] in ('sum', 'prod'):
                ps = cover(t)
                used.update(p for p in cand.get(n[0], ()) if self.part(p, t)); used.update(x for x in n[1] if x in present)
                d, o, m, q = 0, 0, 0, 0
                for p in ps:
                    if ready(p): q += 1; used.add(p); continue
                    e = go(p)
                    if n[0] == 'sum' and T.node[p][0] == 'prod': m += 1; o += max(0, ops[p] - 1); e -= 1
                    else: q += 1; o += ops[p]
                    d = max(d, e)
                w = (m + max(0, q - 1)) if n[0] == 'sum' and m else len(ps) - 1
                ops[t] = o + max(1, w); d += 1
                d = max(d, (len(ps) - 1).bit_length())
            else:
                ks = self.kids(t)
                d = 1 + max(go(x) for x in ks)
                ops[t] = sum(ops[x] for x in ks) + max(1, len(ks) - 1 if n[0] in NARY else 1)
            depth[t] = d
            return d

        g = [t for t in self.goal if t is not None]
        extra = [t for op, l, a, b in self.disc for t in (*a, *b)]
        need, tot = 1, 0
        for t in g:
            d = go(t)
            need = max(need, d + (0 if ops[t] else 1), ops[t]); tot += ops[t]
        for t in extra:
            d = go(t); need = max(need, d + 1)
        need = max(need, len(miss) + 1)
        stuck = 0
        off = sorted({(k[0], k[1], k[2]) for _, k in miss if k[0] != 'raw' and (k[1] or k[2])})
        if off and not self.linear:
            if not any(k in here for k in off) and not any(k[1:] == (0, 0) for _, k in miss if k[0] != 'raw'):
                stuck = 1 if any(abs(k[1]) + abs(k[2]) == 1 for k in off) else 2
            near = lambda k: sum((k[0], k[1] + x, k[2] + y) in off for x, y in ((1, 0), (0, 1), (-1, 0), (0, -1)))
            alone = sum(1 for k in off if k not in here and near(k) < 2)
            stuck += max(0, alone - 1)
            if not self.offreg: need += min(stuck, 2)
        if state[0]:
            if any(k[0] == 'uv' for _, k in miss) or any(k[0] == 'pos' and k[1:] != (0, 0) for _, k in miss): used |= {t for t in present if T.node[t][0] == 'co'}
            res = (need, tot + 2 * len(miss) + ops.get('co', 0) + 3 * stuck, used)
        else: res = None
        self.cache['est'][key] = res
        return res

    def live(self, S):
        """Register bytes that may still matter (approximation: wanted terms with no other copy)."""
        n = Counter(S)
        return [t >= 0 and not self.const(t) for t in S]

    def misplaced(self, S):
        """Groups that are complete but not side by side yet: each needs an extra move."""
        have = set(S)
        tri = {S[4 * i:4 * i + 3] for i in range(4)}
        z, al = S[12:15], {S[3], S[7], S[11], S[15]}
        tri |= {(z[1], z[2], z[0]), (z[2], z[0], z[1]), (z[0],) * 3, (z[1],) * 3, (z[2],) * 3}
        n = 0
        for s in self.moves3:
            k = sum(t in have for t in s)
            if k == 3:
                if s not in tri and not (s[0] == s[1] == s[2] and s[0] in al): n += 1
            elif k and self.T.node[s[0]][0] != 'tex': n += 1          # computed for some channels only
        for t, kids in self.lone:
            if t not in have and all(k in have or self.const(k) for k in kids):
                if not any((k,) * 3 in tri or self.const(k) for k in kids): n += 1      # min/max exist only in the colour unit
        for t in self.movesA:
            if t in have and t not in al and t not in S[:3]: n += 1
        return n

    # --- one step
    def discards_now(self, S, done):
        """First pending comparison whose operands are in place -> (index, left, op, right, alpha)"""
        regs = [S[4 * i:4 * i + 4] for i in range(4)] + list(self.K)
        for i, (op, lane, a, b) in enumerate(self.disc):
            if done >> i & 1: continue
            f = lambda v: next((j for j, r in enumerate(regs) if (tuple(r[:3]) == v if lane == 'rgb' else r[3] == v[0])), None)
            x, y = f(a), f(b)
            if x is not None and y is not None: return i, x, {'!=': 1, '==': 2, '<=': 3}[op], y, lane == 'a'
        return None

    def final(self, S, lo):
        g = self.goal
        ok = lambda v, w: all(q is None or q == p for p, q in zip(v, w))
        c1, a1 = self.colour(S), self.alpha(S)
        ce = next((e for v, (e, w) in c1.items() if ok(v, g[:3])), None) if any(x is not None for x in g[:3]) else (0, 0, 0, 0, 0)
        ae = (0, 0, 0, 0) if g[3] is None else a1.get(g[3])
        if ce is None and g[:3] == (self.k0,) * 3: ce = (2, 0, 7, 2, 0)
        if ce is not None and ae is not None:
            return isa.f1(*(ce[0], 0, *ce[1:]), ae[0], 0, *ae[1:], lo=lo, end=1)
        for v, e in self.format2(S, c1, a1).items():
            if ok(v, g):
                return isa.f2_imm(e[1], 0, lo=lo, end=1) if e[0] == 'imm' else isa.f2(e[0], e[1], e[2], e[3], e[4], lo=lo, end=1)
        for i in range(8):
            v = S[4 * i:4 * i + 4] if i < 4 else self.K[i - 4]
            if ok(v, g): return isa.f2(17, a=i if i < 4 else 12 + i, c=5, lo=lo, end=1)
        return None

    def successors(self, S):
        """yield (new registers, high half + mask bits, low half)"""
        c1, a1 = self.colour(S), self.alpha(S)
        r3 = [S[4 * i:4 * i + 3] for i in range(4)]
        ra = [S[4 * i + 3] for i in range(4)]
        live = self.live(S)
        have3 = [set(x[c] for x in r3) for c in range(3)]
        dead3 = [i for i in (2, 0, 1, 3) if not any(live[4 * i:4 * i + 3])]
        deadA = [i for i in (2, 0, 1, 3) if not live[4 * i + 3]]
        d3 = [i for i in range(4) if i not in dead3 or i in dead3[:1] or i == 3 or i == 0]
        dA = [i for i in range(4) if i not in deadA or i in deadA[:2]]
        cols, als = [(None,)], [(None,)]
        for v, (e, w) in c1.items():
            if e[0] == 0: continue
            new = [x and v[c] not in have3[c] for c, x in enumerate(w)]
            if any(new):
                mask = sum(1 << c for c in range(3) if not w[c])
                for d in d3: cols.append((v, e, d, mask))
        for v, e in a1.items():
            if e[0] == 0 or v in ra: continue
            for d in dA: als.append((v, e, d))
        comp = []
        for c in cols:
            for a in als:
                R = list(S)
                ce, cd, m = (0, 0, 0, 0, 0), 0, 0
                if c[0] is not None:
                    v, ce, cd, m = c
                    for i in range(3):
                        if not m >> i & 1: R[4 * cd + i] = v[i]
                ae, ad = (0, 0, 0, 0), 0
                if a[0] is not None:
                    t, ae, ad = a
                    R[4 * ad + 3] = t
                used = {4 * cd + i for i in range(3)} if c[0] is not None else set()
                if a[0] is not None: used.add(4 * ad + 3)
                comp.append((R, isa.f1(ce[0], cd, *ce[1:], ae[0], ad, *ae[1:], mask=m, lo=0), used))
        for v, e in self.format2(S, c1, a1).items():
            if e[0] != 28 and all(any(S[4 * i + c] == v[c] for i in range(4)) for c in range(4) if v[c] >= 0 and self.want(v[c])): continue
            for d in range(4):
                R = list(S); R[4 * d:4 * d + 4] = v
                w = isa.f2_imm(e[1], d, lo=0) if e[0] == 'imm' else isa.f2(e[0], e[1], e[2], e[3], e[4], d, lo=0)
                comp.append((R, w, set(range(4 * d, 4 * d + 4))))
        for t, w in self.bytes2(S):
            for d in range(4):
                if live[4 * d + 3] : continue
                R = list(S); R[4 * d + 3] = t
                comp.append((R, w | d << 56, {4 * d + 3}))
        # texture reads
        T, present = self.T, set(S)
        co = {c: i for i, c in self.coords(S)}
        reads = [(None,)]
        todo = {k: ch for k, ch in self.texs.items()
                if not any(all(T.ids.get(('tex', *k, c), -9) == S[4 * i + c] for c in ch) for i in range(4))}
        keys = sorted({k for _, k in todo}, key=repr)
        for (name, key), ch in todo.items():
            if key == ('pos', 0, 0): reg = None
            elif key[0] == 'raw':
                reg = next((i for i in range(4) if S[4 * i:4 * i + 4] == key[1:]), None)
                if reg is None: reg = next((16 + i for i in range(4) if self.K[i] == key[1:]), None)
                if reg is None: continue
            elif key in co: reg = co[key]
            else: continue
            texel = [T.mk('tex', name, key, c) for c in range(4)]
            nx = [0]
            if key[0] != 'raw' and not self.linear:
                for n, (dx, dy) in ((1, (1, 0)), (2, (0, 1)), (3, (-1, 0)), (4, (0, -1))):
                    q = (key[0], key[1] + dx, key[2] + dy)
                    if q in keys and q not in co and q != ('pos', 0, 0): nx.append(n)
            for n in nx:
                nc = None
                if n:
                    dx, dy = ((1, 0), (0, 1), (-1, 0), (0, -1))[n - 1]
                    nc = [T.mk('co', key[0], key[1] + dx, key[2] + dy, c) for c in range(4)]
                for d in range(4):
                    if n and d == 1: continue
                    reads.append((texel, nc, d, isa.lo_tex(self.units[name], d, reg, n) & ~isa.LO_NONE | isa.LO_NONE))
        for R, w, used in comp:
            for rd in reads:
                if rd[0] is None:
                    if used: yield tuple(R), w, isa.LO_NONE
                    continue
                texel, nc, d, lo = rd
                if used & set(range(4 * d, 4 * d + 4)) or nc and used & {4, 5, 6, 7}: continue
                Q = list(R)
                if nc: Q[4:8] = nc
                Q[4 * d:4 * d + 4] = texel
                yield tuple(Q), w, lo

    # --- search
    def starts(self):
        T = self.T
        uv = [T.mk('co', 'uv', 0, 0, c) for c in range(4)]
        cov = T.mk('cov')
        base = [self.k0] * 4 + uv + [self.k0] * 4 + [cov if cov in self.nodes or any(cov in (*a, *b) for *_, a, b in self.disc) else self.k0] * 4
        yield tuple(base), None
        for (name, key) in self.texs:
            if key in (('uv', 0, 0), ('pos', 0, 0)):
                for d in (0, 2, 3, 1):
                    S = list(base); S[4 * d:4 * d + 4] = [T.mk('tex', name, key, c) for c in range(4)]
                    yield tuple(S), (self.units[name], key[0] == 'pos', d)

    def search(self):
        t0 = time.time()
        layer = {}
        for S, pre in self.starts():
            e = self.estimate(S)
            if e is not None: layer.setdefault((self.canon(S, e[2]), 0), (None, pre))
        hist, self.cut = [layer], False
        alld = (1 << len(self.disc)) - 1
        for n in range(1, self.max_words + 1):
            for key in sorted(layer, key=lambda k: hist[0][k][1] is not None if n == 1 else 0):
                S, done = key
                dc = self.discards_now(S, done)
                if (done | (1 << dc[0] if dc else 0)) != alld or self.estimate(S)[0] > 1: continue
                lo = isa.lo_out()
                if dc: lo = isa.lo_cmp(lo, *dc[1:])
                w = self.final(S, lo)
                if w is not None: return self.rebuild(hist, key, w)
            nxt = {}
            limit = time.time() - t0 > self.seconds
            share, t1 = max(.7, self.seconds / max(4, len(self.texs) + 2)), time.time()
            for key in layer:
                if nxt and time.time() - t1 > share: self.cut = True; break
                S, done = key
                dc = self.discards_now(S, done)
                nd = done | 1 << dc[0] if dc else done
                for Q, w, lo in self.successors(S):
                    e = self.estimate(Q)
                    if e is None or n + e[0] > self.max_words: continue
                    Q = self.canon(Q, e[2])
                    if Q == S and nd == done or (Q, nd) in nxt: continue
                    if dc: lo = isa.lo_cmp(lo, *dc[1:])
                    nxt[Q, nd] = (key, w | lo, (e[0], e[1] + self.align * self.misplaced(Q)))
            width = (self.width if len(self.texs) < 5 else self.width // 3) if not limit else max(10, self.width // 8)
            if len(nxt) > width:
                self.cut = True
                bits = lambda d: bin(d).count('1')
                best = sorted(nxt, key=lambda k: (nxt[k][2][0], nxt[k][2][1] - bits(k[1]), sum(t >= 0 for t in k[0]) - 2 * len(set(k[0]))))
                # Diversity: only a few register layouts per set of values, or copies of one state fill the beam.
                seen, first, rest = Counter(), [], []
                for k in best:
                    q = (frozenset(k[0]), k[1]); seen[q] += 1
                    (first if seen[q] <= self.per_set else rest).append(k)
                    if len(first) == width: break
                best = (first + rest)[:width]
                nxt = {k: nxt[k] for k in best}
            layer = {k: v[:2] for k, v in nxt.items()}
            hist.append(layer)
            if not layer: break
        raise ShaderError(f'no program with at most {self.max_words} words found')

    def rebuild(self, hist, key, last):
        words = [last]
        for i in range(len(hist) - 1, 0, -1):
            key, w = hist[i][key]
            words.append(w)
        return words[::-1], hist[0][key][1], len(words)

    def lower_bound(self):
        return min(self.estimate(S)[0] for S, p in self.starts() if self.estimate(S))
