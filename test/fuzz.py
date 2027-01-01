# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""Calls single drawing functions of picogfx and of the vendor library with the same random arguments and compares the pictures.

    python test/fuzz.py ELF_PICOGFX ELF_VENDOR h7s7|u5g9 COUNT [FUNCTION ...]

COUNT: calls per function. The programs are those of test/build.sh. Set SHOW=1 to see every call with a different picture,
CULL=1, AA=1 or GRAD=1 to change the state for culling, for smooth edges or for the colour gradient as well."""
import os, random, sys
from compare import HERE, W, Machine, arguments, errors

R = random.Random()
C = lambda: R.choice([0xff2020e0, 0x8020c0f0, 0x60ffffff])
def i(a, b): return lambda: R.randint(a, b)
def f(a, b): return lambda: float(R.choice([round(R.uniform(a, b)), round(R.uniform(a, b) * 2) / 2, round(R.uniform(a, b) * 64) / 64]))
P, S = i(-10, 130), i(0, 90)
p, s = f(-10, 130), f(0.5, 60)
deg = i(0, 360)
fdeg = f(0, 360)
X, XS = i(-10 << 16, 130 << 16), i(1 << 15, 60 << 16)               # 16.16
# arguments; functions with a colour set it themselves, the others use the raster colour
CALLS = {
    'fill_circle': (P, P, i(0, 70), C), 'draw_circle': (P, P, i(0, 70), C),
    'fill_circle_aa': (p, p, s, C), 'draw_circle_aa': (p, p, s, f(0.5, 14), C),
    'fill_rounded_rect': (P, P, S, S, i(0, 40), C), 'draw_rounded_rect': (P, P, S, S, i(0, 40), C),
    'fill_rounded_rect_aa': (p, p, s, s, f(0, 30), C), 'draw_rounded_rect_aa': (p, p, s, s, f(0, 30), f(0.5, 10), C),
    'fill_rect': (P, P, S, S, C), 'draw_rect': (P, P, S, S, C),
    'fill_rect_f': (p, p, s, s, C), 'draw_line': (P, P, P, P, C), 'draw_line_aa': (p, p, p, p, f(0.5, 10), C),
    'fill_triangle': (P, P, P, P, P, P, C), 'fill_triangle_f': (p, p, p, p, p, p, C),
    'fill_quad': (P, P, P, P, P, P, P, P, C), 'fill_quad_f': (p, p, p, p, p, p, p, p, C),
    'draw_triangle_aa': (p, p, p, p, p, p, f(0.5, 10), C),
    'draw_quad_aa': (p, p, p, p, p, p, p, p, f(0.5, 10), C),
    'raster_stroked_arc': (p, p, s, f(0.5, 14), fdeg, fdeg), 'raster_stroked_arc_aa': (p, p, s, f(0.5, 14), fdeg, fdeg),
    'raster_stroked_circle': (p, p, s, f(0.5, 14)), 'raster_stroked_circle_aa': (p, p, s, f(0.5, 14)),
    'raster_circle': (p, p, s), 'raster_circle_aa': (p, p, s), 'raster_rounded_rect': (P, P, S, S, i(0, 40)), 'raster_line': (P, P, P, P),
    'raster_rect_f': (p, p, s, s), 'raster_triangle_f': (p, p, p, p, p, p), 'raster_quad_f': (p, p, p, p, p, p, p, p),
    'raster_rect_fx': (X, X, XS, XS), 'raster_triangle_fx': (X, X, X, X, X, X), 'raster_quad_fx': (X, X, X, X, X, X, X, X),
    'blit': (P, P), 'blit_rounded': (P, P, i(0, 40)), 'blit_rect': (P, P, S, S), 'blit_subrect': (P, P, i(1, 64), i(1, 64), i(0, 40), i(0, 40)),
    'blit_rect_fit': (P, P, S, S), 'blit_subrect_fit': (P, P, i(1, 90), i(1, 90), i(0, 40), i(0, 40), i(1, 30), i(1, 30)),
    'blit_rotate_pivot': (p, p, f(0, 64), f(0, 64), fdeg), 'blit_quad_fit': (p, p, p, p, p, p, p, p),
    'blit_rotate': (P, P, i(0, 3)), 'blit_rotate_partial': (i(0, 40), i(0, 40), i(1, 40), i(1, 40), P, P, i(0, 3)),
    'blit_tri_fit': (p, p, i(0, 0), p, p, i(1, 1), p, p, i(2, 2)), 'blit_subrect_quad_fit': (p, p, p, p, p, p, p, p, i(0, 30), i(0, 30), i(1, 30), i(1, 30)),
    'blit_tri_uv': (p, p, f(0.5, 2), p, p, f(0.5, 2), p, p, f(0.5, 2), f(0, 64), f(0, 64), f(0, 64), f(0, 64), f(0, 64), f(0, 64)),
}
BL_SRC, BL_SIMPLE = 1, 0x504
T1, T2, MODE, STEP, SIZE = i(1, 1), i(2, 2), lambda: R.choice([1, 0x504, 0x501]), f(0, 1), i(40, 64)
def step(): return R.choice([0., 1., R.random(), R.random(), R.random(), R.random(), -.25, 1.25])
for n in ('linear_hor', 'linear_ver'): CALLS['transition_' + n] = (T1, T2, MODE, step, SIZE)
for n in ('cube_hor', 'cube_ver', 'innercube_hor', 'innercube_ver', 'fade', 'fade_zoom'): CALLS['transition_' + n] = (T1, T2, MODE, step, SIZE, SIZE)
for n in ('stack_hor', 'stack_ver'): CALLS['transition_' + n] = (T1, T2, step, SIZE, SIZE)
CULL, AA, GRAD = os.environ.get('CULL'), os.environ.get('AA'), os.environ.get('GRAD')

class Program:
    def __init__(self, elf, chip, own):
        self.m, self.own = Machine(elf, chip, os.path.join(HERE, '..', 'build', 'pgx_sim.dll')), own
        if self.m.call('t_init'): sys.exit('t_init failed: ' + elf)
    def call(self, name, args=()):
        ints = [int(x) for x in args if not isinstance(x, float)]
        return self.m.call(('pgx_' if self.own else 'nema_') + name, *ints, fl=[x for x in args if isinstance(x, float)][:16])
    def state(self):
        """error codes, and whether the simulator has found something wrong with the list"""
        s = self.m.stats(); wrong = s.errors != getattr(self, 'seen', 0); self.seen = s.errors
        return errors(self.m, 'pgx_' if self.own else 'nema_'), wrong
    def draw(self, name, args, blend, cull=0, aa=0):
        m = self.m
        cl = m.sym['CL']
        self.call('cl_rewind', (cl,)); self.call('cl_bind', (cl,))
        m.call('test_reset')
        self.call('set_blend', (blend, 0, -1, -1))
        self.call('set_raster_color', (0xff30c040,))
        if name.startswith('blit'):
            self.call('bind_src_tex', (m.sym['test_mem'] + 0x14000, 64, 64, 1, -1, 0))
            self.call('set_blend', (blend, 0, 1, -1))
        if name.startswith('transition'):
            for unit, at in (1, 0x14000), (2, 0x10000): self.call('bind_tex', (unit, m.sym['test_mem'] + at, 64, 64, 1, -1, 1))
        self.call('tri_cull', (cull,))
        self.call('enable_aa', [aa >> k & 1 for k in range(4)])
        if GRAD:
            self.call('set_clip', (20, 15, 90, 80))
            self.call('set_gradient', (250., 10., 30., 255., -1.5, -.25, 1.75, .5, .25, 1.25, -.5, -.75))
            self.call('enable_gradient', (1,))
        self.call(name, args)
        if aa: self.call('raster_quad_f', (3., 3., 9.5, 4., 9., 9.5, 2.5, 8.))        # does the function change the flags?
        self.call('tri_cull', (0,))
        self.call('enable_gradient', (0,))
        self.call('enable_aa', (0, 0, 0, 0))
        self.call('cl_submit', (cl,))
        return bytes(m.u.mem_read(m.sym['test_mem'], W * W * 4))

def main():
    own, vendor, chip, count = arguments(__doc__, 4)[:4]
    if not count.isdigit() or int(count) < 1: sys.exit('COUNT must be at least 1')
    if set(sys.argv[5:]) - set(CALLS): sys.exit('unknown function: ' + ' '.join(sorted(set(sys.argv[5:]) - set(CALLS))))
    a, b = Program(own, chip, True), Program(vendor, chip, False)
    bad = 0
    for name in sys.argv[5:] or CALLS:
        if ('nema_' + name) not in b.m.sym or ('pgx_' + name) not in a.m.sym: print('%-26s missing' % name); bad += 1; continue
        R.seed(name)
        different, first, most = 0, '', 0
        for _ in range(int(count)):
            args = [g() for g in CALLS[name]]
            blend = R.choice([BL_SRC, BL_SIMPLE])
            cull = R.choice([0, 1, 2, 3]) << 28 if CULL else 0
            aa = R.choice([15, 15, 5, 10]) if AA else 0
            x, y = a.draw(name, args, blend, cull, aa), b.draw(name, args, blend, cull, aa)
            m, n = a.state(), b.state()
            if m[1] or m[0] != n[0]:
                print('   %s%s blend %x: errors %s, the vendor library %s' % (name, args, blend, m, n)); different += x == y; continue
            if x == y: continue
            n = sum(x[k:k + 4] != y[k:k + 4] for k in range(0, len(x), 4))
            text = '%s blend %x: %d pixels' % (args, blend, n)
            if os.environ.get('SHOW') == '1': print('   ', text)
            different += 1; most = max(most, n); first = first or text
        bad += different > 0
        print('%-26s %4d of %s different %s' % (name, different, count, ', at most %d pixels, first: %s' % (most, first) if different else ''), flush=True)
    sys.exit(bad != 0)

if __name__ == '__main__': main()
