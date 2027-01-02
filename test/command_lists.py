# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""Compares the functions for command lists: lists of every kind (growing, of fixed size, in memory of the program, circular,
with sectors) that are filled in several ways, bound again, rewound, called, jumped to, destroyed while bound and used although
they are full.

    python test/command_lists.py ELF_PICOGFX ELF_VENDOR h7s7|u5g9 [FIRST COUNT]

Every command draws a pixel in a colour of its own, so the picture shows which commands the GPU has executed, and in which order.
Results and error codes have to be the same as well."""
import random, sys
from compare import arguments
from direct import Direct

RINGS = 'circular', 'sectors'
LISTS, BUFFER, WORDS = 0x3000, 0x3600, 0x3800                       # in the data area
CONST, SET = 0x1d8, 1

class Player(Direct):
    def begin(self):
        super().begin(); self.marks = 0; self.live = {}; self.call('set_blend', (SET, 0, -1, -1))
        self.call('cl_submit', (self.m.sym['CL'],)); self.call('cl_rewind', (self.m.sym['CL'],))
    def mark(self, R):
        """the commands of a pixel; sometimes one that is already there"""
        i = self.marks if R.random() < .9 else R.randrange(self.marks + 1); self.marks += 1
        x, y = i % 128, i // 128 % 128; colour = 0xff000000 | self.marks * 77777 & 0xffffff
        return [0x12c, colour, 0x104, y << 16 | x, 0x108, (y + 1) << 16 | x + 1, 0x100, 2]

def create(p, R, name, kind):
    at = LISTS + 64 * name
    if kind == 'growing': p.struct('cl_create', at)
    elif kind == 'memory': p.struct('buffer_create', BUFFER, 2048); p.struct('cl_create_prealloc', at, p.data + BUFFER)
    else: p.struct('cl_create_sized', at, R.choice([512, 1024, 2048]) if kind == 'fixed' else 2048 if kind == 'circular' else 4096)
    p.live[name] = kind

def bind(p, name):
    """A ring is made anew, as the original loses what is written after it has been bound a second time."""
    kind, at = p.live[name], p.data + LISTS + 64 * name
    if kind in RINGS: ring(p, name); p.call('cl_destroy', (at,)); create(p, None, name, kind)
    if kind == 'circular': p.call('cl_bind_circular', (at,))
    elif kind == 'sectors': p.call('cl_bind_sectored_circular', (at, 4))
    else: p.call('cl_bind', (at,))

def fill(p, R, many):
    """commands in one of four ways"""
    way = R.randrange(4)
    if way == 0:
        for _ in range(many):
            w = p.mark(R)
            for i in range(0, 8, 2): p.call('cl_add_cmd', (w[i], w[i + 1]))
    elif way == 1:
        while many > 0:
            n = min(many, R.choice([1, 2, 5, 13])); w = sum((p.mark(R) for _ in range(n)), []); many -= n
            p.put(WORDS, '%dI' % len(w), *w); p.add('cl_add_multiple_cmds', len(w) // 2, p.data + WORDS)
    elif way == 2:
        for _ in range(many):
            at = p.call('cl_get_space', (4,)); w = p.mark(R)
            p.result.append(at != 0)
            if at:
                for i, v in enumerate(w): p.m.u.mem_write(at + 4 * i, v.to_bytes(4, 'little'))
    else:
        for _ in range(many): x, y = R.randrange(128), R.randrange(100, 128); p.call('fill_rect', (x, y, 1, 1, 0xff000000 | R.getrandbits(24)))

def ring(p, n):
    """How much of a ring has gone to the GPU before it is submitted is not the same."""
    if p.live[n] in RINGS: p.call('cl_submit', (p.data + LISTS + 64 * n,))

def scene(p, R):
    main = p.m.sym['CL']; names = range(4)
    for n in names: create(p, R, n, R.choice(['growing', 'growing', 'fixed', 'memory'] if n != 3 else ['circular', 'sectors', 'growing']))
    if [p.live[n] for n in names].count('memory') > 1:
        for n in names:
            if p.live[n] == 'memory': create(p, R, n, 'fixed')
    closed, entered, bound = set(), set(), None
    target = lambda n: main if n is None else p.data + LISTS + 64 * n
    p.call('cl_bind', (main,))
    for _ in range(R.randrange(5, 30)):
        what = R.choice(['fill'] * 5 + ['bind'] * 4 + ['end'] * 2 + ['branch'] * 3 + ['jump', 'submit', 'submit', 'rewind', 'ask', 'ask', 'destroy', 'unbind', 'nothing', 'twice', 'no_irq'])
        if what in ('bind', 'unbind', 'nothing', 'submit', 'no_irq', 'branch') and bound == 3: ring(p, 3)
        if what == 'fill' and bound not in closed: fill(p, R, R.choice([1, 3, 10, 40, 120]))
        elif what == 'bind': bound = R.choice([None, *names]); p.call('cl_bind', (main,)) if bound is None else bind(p, bound)
        elif what == 'end' and bound in (0, 1, 2) and bound not in closed and bound not in entered: p.call('cl_return'); closed.add(bound)
        elif what == 'branch' and closed and bound in (None, 3):
            n = R.choice(sorted(closed)); p.call('cl_branch', (target(n),)); entered.add(bound)
        elif what == 'jump' and bound is None and closed - {None}:
            # nothing may follow in this list, which is therefore submitted and begun again
            n = R.choice(sorted(closed)); p.call('cl_submit', (main,)); p.call('cl_rewind', (main,)); p.call('cl_bind', (main,))
        elif what in ('submit', 'no_irq') and bound not in closed:
            n = bound if R.random() < .7 else None
            if n not in closed: p.call('cl_submit' if what == 'submit' else 'cl_submit_no_irq', (target(n),)); p.add('cl_wait', target(n))
        elif what == 'rewind':
            n = R.choice([None, *names])
            if not (n in entered and n in (0, 1, 2)): ring(p, n) if n is not None else None; p.call('cl_rewind', (target(n),)); closed.discard(n); entered.discard(n)
        elif what == 'ask':
            n = R.choice([None, *names]); p.add('cl_enough_space', R.choice([1, 10, 100])) if bound not in closed else None; full = p.call('cl_almost_full', (target(n),))
            if n is None or p.live[n] in ('fixed', 'memory'): p.result.append(full) # the others have different pieces
            p.result.append(p.call('cl_get_bound') != 0)
        elif what == 'destroy':
            n = R.choice(names)
            if n not in closed and None not in entered and 3 not in entered:
                ring(p, n); p.call('cl_destroy', (target(n),)); kind = p.live.pop(n); p.result.append(p.call('cl_get_bound') != 0)
                if bound == n: bound = 'none'
                if kind == 'memory': kind = 'fixed'
                create(p, R, n, kind)
                if bound == 'none': p.call('cl_bind', (main,)); bound = None
        elif what == 'unbind': p.call('cl_unbind'); p.call('cl_add_cmd', (0x12c, 5)); p.add('cl_enough_space', 3); p.call('cl_bind', (main,)); bound = None
        elif what == 'nothing': p.call(R.choice(['cl_bind', 'cl_submit', 'cl_branch', 'cl_jump', 'cl_rewind']), (0,)); p.call('cl_bind', (main,)); bound = None
        elif what == 'twice' and bound is not None: bind(p, bound)
        p.result.append(p.call('get_error'))
    ring(p, 3); p.call('cl_bind', (main,)); p.call('cl_submit', (main,))
    for n in names: ring(p, n); p.call('cl_destroy', (target(n),))

def main():
    own, vendor, chip, first, count = arguments(__doc__, 3)[:3] + [0, 200] if len(sys.argv) < 6 else [*sys.argv[1:4], int(sys.argv[4]), int(sys.argv[5])]
    a, b, bad, full = Player(own, chip, True), Player(vendor, chip, False), 0, 0
    for seed in range(first, first + count):
        if seed % 200 == 199: a, b = Player(own, chip, True), Player(vendor, chip, False)
        r = []
        for p in (a, b): p.begin(); scene(p, random.Random(seed)); r.append(p.end())
        if 8 in r[0][1] or 8 in r[1][1]:                            # a full list: where it ends is not the same
            full += 1; a, b = Player(own, chip, True), Player(vendor, chip, False)
        elif r[0] != r[1]:
            bad += 1; n = sum(r[0][0][i:i + 4] != r[1][0][i:i + 4] for i in range(0, 65536, 4))
            at = next((i for i, (x, y) in enumerate(zip(r[0][1], r[1][1])) if x != y), None)
            print('%d: %d pixels different%s' % (seed, n, '' if at is None else ', result %d: %x, original %x' % (at, r[0][1][at] & 0xffffffff, r[1][1][at] & 0xffffffff)))
            a, b = Player(own, chip, True), Player(vendor, chip, False)
    print('%d of %d different, %d with full lists left out' % (bad, count, full))
    return bad != 0

if __name__ == '__main__': sys.exit(main())
