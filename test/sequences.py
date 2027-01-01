# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""Draws random sequences of state changes and drawing functions with picogfx and with the vendor library and compares the
pictures: does every function leave the state as the original does, within a list and in the next one?

    python test/sequences.py ELF_PICOGFX ELF_VENDOR h7s7|u5g9 COUNT [FIRST_SEED]

The programs are those of test/build.sh. Prints sequences that differ, shortened to what is needed. Left out are functions
after which the state is known to differ, see the README: vector graphics and filters."""
import os, random, struct, sys
from compare import Machine, W, HERE, arguments

R = random.Random()
NONE = 0xffffffff
i = lambda a, b: R.randint(a, b)
f = lambda a, b: struct.unpack('f', struct.pack('f', R.choice([R.randint(a, b), R.uniform(a, b)])))[0]
colour = lambda: R.choice([0xff0000ff, 0xffffffff, 0x8040c020, 0xc0ff8040, 0xff302018])
tex = lambda: R.choice([1, 1, 2])
flag = lambda: i(0, 1)
xy = lambda n: [f(0, 127) for _ in range(2 * n)]
MODES = [1, 0x504, 0x501, 1 | 1 << 26, 0x504 | 1 << 27, 1 | 1 << 29, 0x504 | 1 << 28, 1 | 1 << 30, 1 | 1 << 31, 0x504 | 1 << 20, 0x700, 0x801]

def matrix():
    turn = R.random() < .4
    return [f(-2, 2) if turn else R.choice([.5, 1., 2.]), f(-1, 1) if turn else 0., f(-40, 40), f(-1, 1) if turn else 0.,
            f(-2, 2) if turn else R.choice([.5, 1., 2.]), f(-40, 40), 0., 0., 1.]

def raw():
    """a register written with a raw command: MATMULT, colours, keys, constants"""
    return R.choice([(0x118, 0), (R.choice([0x12c, 0x1d4, 0x1d8, 0x204, 0x208, 0x20c]), colour())])

def raw_matrix():
    """MM02 and MM12 first, as MM02 after MM12 would reset the others"""
    m, words = matrix(), []
    for n in 2, 5, 0, 1, 3, 4, 6, 7, 8: words += [0x160 + 4 * n, struct.unpack('<I', struct.pack('<f', m[n]))[0]]
    return 10, tuple(words + [0x118, 0])

STATE = {
    'set_blend': lambda: (R.choice(MODES), 0, R.choice([NONE, 1, 1, 2]), NONE), 'set_const_color': lambda: (colour(),),
    'set_raster_color': lambda: (colour(),), 'set_recolor_color': lambda: (colour(),), 'set_tex_color': lambda: (colour(),),
    'set_src_color_key': lambda: (colour(),), 'set_dst_color_key': lambda: (colour(),),
    'set_clip': lambda: (i(-5, 60), i(-5, 60), i(20, 128), i(20, 128)), 'enable_aa': lambda: [flag() for _ in range(4)],
    'tri_cull': lambda: (R.choice([0, 0, 1, 2, 3]) << 28,), 'enable_gradient': lambda: (R.choice([0, 0, 1]),),
    'set_gradient': lambda: [f(0, 255) for _ in range(4)] + [f(-2, 2) for _ in range(8)],
    'set_matrix': lambda: (matrix(),), 'set_matrix_translate': lambda: (f(-40, 40), f(-40, 40)),
    'set_matmul_ctrl': lambda: (0,), 'matmul_bypass': lambda: (flag(),), 'cl_add_cmd': raw, 'cl_add_multiple_cmds': raw_matrix, 'set_rop_const_color': lambda: (colour(),), 'NEXT': lambda: (),
}
DRAW = {
    'raster_rect': lambda: (i(0, 100), i(0, 100), i(1, 90), i(1, 90)), 'raster_triangle_f': lambda: xy(3),
    'raster_quad_f': lambda: xy(4), 'raster_line': lambda: [i(0, 127) for _ in range(4)],
    'raster_rounded_rect': lambda: (i(0, 80), i(0, 80), i(1, 60), i(1, 60), i(0, 30)), 'raster_circle': lambda: (f(20, 100), f(20, 100), f(1, 40)),
    'raster_circle_aa': lambda: (f(20, 100), f(20, 100), f(1, 40)), 'fill_rect': lambda: (i(0, 100), i(0, 100), i(1, 60), i(1, 60), colour()),
    'fill_circle': lambda: (i(20, 100), i(20, 100), i(1, 40), colour()), 'fill_rounded_rect_aa': lambda: (f(0, 60), f(0, 60), f(5, 60), f(5, 60), f(0, 20), colour()),
    'draw_rounded_rect': lambda: (i(0, 60), i(0, 60), i(1, 60), i(1, 60), i(0, 24), colour()), 'draw_rect': lambda: (i(0, 60), i(0, 60), i(1, 60), i(1, 60), colour()),
    'draw_triangle_aa': lambda: xy(3) + [f(-3, 9), colour()], 'draw_quad_aa': lambda: (f(0, 30), f(0, 30), f(80, 127), f(0, 30), f(80, 127), f(80, 127), f(0, 30), f(80, 127), f(-1, 9), colour()),
    'draw_circle': lambda: (i(20, 100), i(20, 100), i(1, 40), colour()), 'draw_circle_aa': lambda: (f(20, 100), f(20, 100), f(4, 40), f(1, 6), colour()), 'draw_line': lambda: [i(0, 127) for _ in range(4)] + [colour()],
    'clear': lambda: (colour(),), 'blit': lambda: (i(-20, 90), i(-20, 90)), 'blit_rect_fit': lambda: (i(0, 60), i(0, 60), R.choice([0, i(-9, 90), i(1, 90), i(1, 90)]), i(0, 90)),
    'transition_fade_zoom': lambda: (1, 2, 1, R.choice([0., 1., R.random()]), i(20, 64), i(20, 64)),
    'blit_rounded': lambda: (i(0, 60), i(0, 60), i(1, 30)), 'blit_rotate': lambda: (i(0, 60), i(0, 60), i(0, 7)),
    'blit_quad_fit': lambda: (f(0, 20), f(0, 20), f(90, 120), f(0, 20), f(80, 120), f(80, 120), f(0, 30), f(80, 120)),
    'transition_fade': lambda: (1, 2, 1, R.random(), i(20, 64), i(20, 64)), 'transition_stack_hor': lambda: (1, 2, R.random() * .9, i(20, 64), i(20, 64)),
    'transition_cube_ver': lambda: (1, 2, 1, R.uniform(.1, .9), i(30, 64), i(30, 64)),
}

class Library:
    def __init__(self, elf, chip, own):
        self.m, self.prefix = Machine(elf, chip, os.path.join(HERE, '..', 'build', 'pgx_sim.dll')), 'pgx_' if own else 'nema_'
        if self.m.call('t_init'): sys.exit('t_init failed: ' + elf)
        self.list = self.m.sym['CL']
        self.room = self.m.sym['test_mem'] + 0x1f000
    def call(self, name, args=()):
        ints = []
        for x in args:
            if isinstance(x, list): self.m.u.mem_write(self.room, struct.pack('<%df' % len(x), *x)); ints.append(self.room)
            elif isinstance(x, tuple): self.m.u.mem_write(self.room, struct.pack('<%dI' % len(x), *x)); ints.append(self.room)
            elif not isinstance(x, float): ints.append(x)
        self.m.call(self.prefix + name, *ints, fl=[x for x in args if isinstance(x, float)][:16])
    def next(self, submit=True):
        if submit: self.call('cl_submit', (self.list,))
        self.call('cl_rewind', (self.list,)); self.call('cl_bind', (self.list,))
    def draw(self, steps):
        memory = self.m.sym['test_mem']
        self.next(False)
        self.m.call('test_reset')
        for name, args in (('set_clip', (0, 0, W, W)), ('tri_cull', (0,)), ('enable_aa', (0, 0, 0, 0)), ('enable_gradient', (0,)), ('set_gradient', (0.,) * 12),
                           ('bind_tex', (1, memory + 0x14000, 64, 64, 1, NONE, 1)), ('bind_tex', (2, memory + 0x10000, 64, 64, 1, NONE, 1)),
                           ('set_const_color', (NONE,)), ('set_recolor_color', (NONE,)), ('set_tex_color', (0,)), ('set_src_color_key', (0,)),
                           ('set_dst_color_key', (0,)), ('set_rop_const_color', (0,)), ('set_blend', (1, 0, 1, NONE)), ('blit', (0, 0)),
                           ('set_raster_color', (0xff30c040,))): self.call(name, args)
        for name, args in steps:
            if name == 'NEXT': self.next()
            else: self.call(name, args)
        self.call('cl_submit', (self.list,))
        return bytes(self.m.u.mem_read(memory, W * W * 4))

def main():
    a = arguments(__doc__, 4)
    count, first = int(a[3]), int(a[4]) if len(a) > 4 else 0
    both = [Library(a[0], a[2], True), Library(a[1], a[2], False)]
    known = lambda table: [n for n in table if n == 'NEXT' or all(l.prefix + n in l.m.sym for l in both)]
    state, draw = known(STATE), known(DRAW)
    missing = (set(STATE) - set(state)) | (set(DRAW) - set(draw))
    if missing: sys.exit('not in both programs: ' + ' '.join(sorted(missing)))

    def difference(steps):
        x, y = (l.draw(steps) for l in both)
        return sum(x[k:k + 4] != y[k:k + 4] for k in range(0, len(x), 4))

    bad = 0
    for seed in range(first, first + count):
        R.seed(seed)
        steps = []
        for _ in range(i(4, 24)):
            table, names = (STATE, state) if R.random() < .55 else (DRAW, draw)
            name = R.choice(names); steps.append((name, table[name]()))
        n = difference(steps)
        if not n: continue
        bad += 1
        k = 0
        while k < len(steps):                                   # leave out every step that is not needed
            shorter = steps[:k] + steps[k + 1:]
            if difference(shorter): steps = shorter
            else: k += 1
        print('seed %d: %d pixels: %s' % (seed, n, '; '.join('%s%s' % (s, tuple(v)) for s, v in steps)), flush=True)
    print('%d sequences, %d different' % (count, bad))
    return bad != 0

if __name__ == '__main__': sys.exit(main())
