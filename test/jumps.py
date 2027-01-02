# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""Jumps and calls between command lists of every pair of kinds, with few and many commands, rings of any size, and the memory pools: all eight in
use at the same time.

    python test/jumps.py ELF_PICOGFX ELF_VENDOR h7s7|u5g9"""
import itertools, random, sys
from compare import arguments
from command_lists import CONST, LISTS, RINGS, Player, bind, create, fill, ring
from unicorn import UcError

KINDS = ['growing', 'fixed', 'memory', 'circular', 'sectors']
OPERATIONS = ['cl_jump', 'cl_branch']
POOLS = 0x5800

class Pools(Player):
    def tsi(self, name): return name if self.own else 'tsi_' + name
    def call(self, name, args=(), *more):
        if not name.startswith('tsi_'): return super().call(name, args, *more)
        return self.m.call(name, *args)

def jump(p, R, kinds, before, inside, after, operation, back, how):
    main = p.m.sym['CL']; at = lambda n: p.data + LISTS + 64 * n
    for n, k in enumerate(kinds): create(p, R, n, k)
    bind(p, 1); fill(p, R, inside)
    if back: p.call('cl_return')
    bind(p, 0); fill(p, R, before); p.call(operation, (at(1),)); p.result.append(p.call('cl_get_bound') != 0); p.result.append(p.call('get_error'))
    if after: fill(p, R, after)
    p.call(how, (at(0),)); p.result.append(p.call('get_error')); p.call('cl_wait', (at(0),)); p.call('cl_unbind'); p.call('cl_bind', (main,))
    p.call('fill_rect', (100, 100, 9, 9, 0xffffffff)); p.call('cl_submit', (main,)); p.call('cl_wait', (main,)); p.result.append(p.call('get_error'))

def much(p, R, kind, many):
    """many commands at once, more than a new piece of a growing list usually has"""
    create(p, R, 0, kind); bind(p, 0); fill(p, R, 3); w = sum((p.mark(R) for _ in range(many // 4)), []); p.put(0x5800, '%dI' % len(w), *w)
    p.add('cl_add_multiple_cmds', len(w) // 2, p.data + 0x5800); p.result.append(p.call('get_error')); p.call('cl_submit', (p.data + LISTS,)); p.call('cl_bind', (p.m.sym['CL'],))

def sectors(p, R, size, count, many):
    """rings of any size with any number of sectors"""
    at = p.data + LISTS; p.struct('cl_create_sized', LISTS, size); p.result.append(p.call('get_error')); p.call('cl_bind_sectored_circular', (at, count & 0xffffffff))
    p.result += [p.call('get_error'), p.call('cl_get_bound') != 0]; fill(p, R, many); p.result.append(p.call('get_error'))
    p.call('cl_submit', (at,)); p.call('cl_wait', (at,)); p.result.append(p.call('get_error')); p.call('cl_bind', (p.m.sym['CL'],))

def last_return(p, R, size, commands):
    """the return command near the end of a list"""
    main = p.m.sym['CL']; at = p.data + LISTS; p.struct('cl_create_sized', LISTS, size) if size else p.struct('cl_create', LISTS); p.call('cl_bind', (at,))
    for _ in range(commands // 4):
        w = p.mark(R)
        for i in range(0, 8, 2): p.call('cl_add_cmd', (w[i], w[i + 1]))
    for i in range(commands % 4): p.call('cl_add_cmd', (CONST, i))
    p.call('cl_return'); error = p.call('get_error'); p.result.append(error); p.call('cl_bind', (main,))
    if not error: p.call('cl_branch', (at,)); fill(p, R, 2); p.result.append(p.call('get_error'))
    p.call('cl_submit', (main,)); p.call('cl_wait', (main,))

def fits(kinds, amounts):
    """Where a list without room ends is not the same. And a ring that has begun again at its start has no meaning as a target."""
    return all(k not in ('fixed', 'memory') or n < 9 for k, n in zip(kinds, amounts)) and (kinds[1] not in RINGS or amounts[1] < 50)

def pools(p, R):
    base = p.data + POOLS; size = 1024; order = list(range(8)); R.shuffle(order); blocks = []
    offset = lambda a: a - base if a else -1
    for k in order: p.add(p.tsi('malloc_init_pool_aligned'), k, base + k * size, 0x40000000 + k * 0x100000, size, 1, R.choice([8, 16, 32, 64]))
    for _ in range(60):
        if R.random() < .6 or not blocks:
            a = p.call(p.tsi('malloc_pool'), (R.randrange(8), R.choice([1, 16, 50, 200, 700]))); p.result.append(offset(a))
            if a: blocks.append(a)
        else: p.call(p.tsi('free'), (blocks.pop(R.randrange(len(blocks))),))
        a = R.choice(blocks) if blocks and R.random() < .8 else base + R.randrange(-64, 8 * size + 64)
        p.result.append(p.call(p.tsi('virt2phys'), (a,))); k = R.randrange(9); p.result.append(offset(p.call(p.tsi('phys2virt'), (0x40000000 + k * 0x100000 + R.randrange(size + 32),))))

def main():
    own, vendor, chip = arguments(__doc__, 3)[:3]; bad = n = 0; a = b = None
    amounts = [(1, 1), (40, 3), (3, 7), (3, 200), (150, 150)]
    jobs = [('%s from %s to %s, %d and %d commands%s%s, %s' % (o, *k, *m, ', back' if back else '', ', more' if after else '', how), jump, (k, *m, after, o, back, how))
            for k in itertools.product(KINDS, KINDS) if k.count('memory') < 2 for m in amounts if fits(k, m) for o in OPERATIONS for back in (0, 1) if o == 'cl_jump' or back for after in (0, 5)
            if o != 'cl_jump' or not after for how in ('cl_submit', 'cl_submit_no_irq')]
    jobs += [('%d commands at once, %s' % (k, kind), much, (kind, k)) for kind in KINDS[:1] + KINDS[3:] for k in (8, 60, 100, 128, 140, 200, 400, 700) if kind == 'growing' or k <= 100]   # the original writes beyond a ring that is too small
    jobs += [('ring of %d bytes with %d sectors' % (size, k), sectors, (size, k, 9)) for size in (500, 512, 1000, 1020, 1024, 1028, 1500, 1536, 2000, 2048, 2056, 3000, 3072, 4096, 6000)
             for k in (-1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 16, 20, 100)]
    jobs += [('return after %d commands in %s bytes' % (k, size or 'more'), last_return, (size, k)) for size in (0, 128, 256, 512) for k in range(1, 140)]
    jobs += [('pools %d' % i, pools, ()) for i in range(200)]
    for i, (name, what, args) in enumerate(jobs):
        if i % 150 == 0: a, b = Pools(own, chip, True), Pools(vendor, chip, False)
        n += 1; r = []
        for p in (a, b):
            p.begin(); R = random.Random(i)
            try: what(p, R, *args); r.append(p.end())
            except (UcError, RuntimeError) as e: r.append(str(e)[:70])
        if r[0] == r[1]: continue
        bad += 1; a, b = Pools(own, chip, True), Pools(vendor, chip, False)
        if isinstance(r[0], str) or isinstance(r[1], str): print('%s: %s, original %s' % (name, *[x if isinstance(x, str) else 'goes on' for x in r])); continue
        k = sum(r[0][0][j:j + 4] != r[1][0][j:j + 4] for j in range(0, 65536, 4)); at = [(j, x, y) for j, (x, y) in enumerate(zip(r[0][1], r[1][1])) if x != y]
        print('%s: %d pixels, results %s' % (name, k, at[:3]))
    print('%d of %d different' % (bad, n))
    return bad != 0

if __name__ == '__main__': sys.exit(main())
