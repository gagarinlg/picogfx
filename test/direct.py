# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""Compares functions which the pictures do not reach: lists that grow, jump and call each other, glyphs given by their numbers,
sizes of texts and textures, colours and depth over a triangle, rings, matrices of four columns, shapes with dashes, paths with a given box,
generated fonts, registers, the depth buffer.

    python test/direct.py ELF_PICOGFX ELF_VENDOR h7s7|u5g9 [FIRST COUNT]

Arguments are random. The last bit of a coordinate can differ, which shows in a few pixels about once in 200 comparisons. Otherwise picture, results, error codes and everything written through pointers have to be the same."""
import ctypes, os, random, struct, sys
from compare import arguments
from vg_blend import Vector

OUT = 0x2000                                                        # results, in the data area

class Direct(Vector):
    def __init__(self, elf, chip, own): super().__init__(elf, chip, own); self.chip = chip
    def begin(self):
        m, cl = self.m, self.m.sym['CL']
        self.call('cl_rewind', (cl,)); self.call('cl_bind', (cl,)); m.call('test_reset')
        m.u.mem_write(self.target, bytes([32, 48, 64, 255]) * 16384); m.u.mem_write(self.source, self.texels)
        m.u.mem_write(self.data + OUT, bytes(256)); self.result = []
    def add(self, name, *args): self.result.append(self.call(name, args))
    def end(self):
        m = self.m; self.call('cl_submit', (m.sym['CL'],))
        return (bytes(m.u.mem_read(self.target, 65536)), self.result, bytes(m.u.mem_read(self.data + OUT, 256)),
                self.call('vg_get_error'), self.call('get_error'))
    def struct(self, name, offset, *args):
        """calls a function that returns a structure"""
        self.call(name, (self.data + offset, *args)); return self.data + offset

def lists(p, R):
    """a list that calls two others, one of which grows, and ends in a third"""
    a, b, c = (p.struct('cl_create' if i != 1 else 'cl_create_sized', 0x3000 + 64 * i, *([2048] if i == 1 else [])) for i in range(3))
    many = R.randrange(1, 260)
    p.call('cl_bind', (a,))
    for i in range(many): p.call('fill_rect', (i % 16 * 8, i // 16 * 7, 6, 5, 0xff000000 | i * 77777 & 0xffffff))
    p.call('cl_return')
    p.call('cl_bind', (b,))
    n = R.randrange(1, 9); p.put(0x3100, '%dI' % (2 * n), *sum(([0x1d8, R.getrandbits(32)] for _ in range(n)), []))
    p.add('cl_add_multiple_cmds', n, p.data + 0x3100)
    p.call('fill_circle', (R.randrange(128), 90, 12, 0xff30e080)); p.call('cl_return')
    p.call('cl_bind', (c,)); p.call('fill_rect', (100, 100, 20, 20, 0xffffffff))
    p.call('cl_bind', (p.m.sym['CL'],)); p.call('bind_dst_tex', (p.target, 128, 128, 1, 512)); p.call('set_clip', (0, 0, 128, 128)); p.call('set_blend', (1, 0, -1, -1))
    for x in (a, b): p.call('cl_branch', (x,)); p.call('draw_line', (3, 3, 90, R.randrange(128), 0xff00ffff))
    p.call('cl_jump', (c,))
    p.call('cl_submit', (p.m.sym['CL'],)); p.add('cl_wait', p.m.sym['CL'])
    for x in (a, b, c): p.call('cl_destroy', (x,))
    p.call('cl_rewind', (p.m.sym['CL'],)); p.call('cl_bind', (p.m.sym['CL'],))

def triangles(p, R):
    f = lambda a=0, b=128: round(R.uniform(a, b), 2)
    p.call('set_blend', (0x501 if R.random() < .5 else 1, 0, -1, -1)); p.call('set_raster_color', (R.getrandbits(32),)); p.call('enable_gradient', (1,))
    v = [f() for _ in range(6)]; p.put(0x3100, '12f', *[f(0, 255) for _ in range(12)])
    p.call('interpolate_tri_colors', (*v, *(p.data + 0x3100 + 16 * i for i in range(3)))); p.call('raster_triangle_f', v)
    if R.random() < .5: p.call('interpolate_rect_colors', (5, 7, 40, 30, *(p.data + 0x3100 + 16 * i for i in range(3)))); p.call('raster_rect', (5, 7, 40, 30))
    p.call('enable_gradient', (0,))
    p.call('interpolate_tri_depth', (v[0], v[1], f(0, 1), v[2], v[3], f(0, 1), v[4], v[5], f(0, 1)))
    p.call('raster_triangle_p0_f', v[:2]); p.call('raster_triangle_p1_f', v[2:4]); p.call('raster_triangle_p2_f', v[4:6])
    p.call('bind_src_tex', (p.source, 64, 64, 1, 256, R.randrange(2))); p.call('set_blend', (1, 0, 1, -1))
    # not below 32: on the STM32H7S7 the original then overwrites its own programs, and nothing is drawn any more
    low = R.randrange(100); p.call('blit_contrast_linear', (R.randrange(64), R.randrange(64), 64, 64, low, low + R.randrange(32, 156)))

def texts(p, R):
    s = ''.join(R.choice(['A', 'B', ' ', '\n', 'AB', '\u00e4', '\u20ac', '\U0001f600', 'x']) for _ in range(R.randrange(12))).encode() + b'\0'
    p.m.u.mem_write(p.data + 0x3000, s); o = p.data + OUT
    f = p.m.sym['vfont']; p.call('vg_bind_font', (f,)); p.call('vg_set_font_size', (float(R.randrange(5, 40)),))
    for wrap in (0, 1): p.add('vg_string_get_bbox', p.data + 0x3000, o + 8 * wrap, o + 8 * wrap + 4, R.choice([0., 50., 128.]), wrap)
    p.call('vg_paint_set_type', (p.paint, 0)); p.call('vg_paint_set_paint_color', (p.paint, 0xff40c0ff)); p.call('vg_set_fill_rule', (1,))
    p.put(0x3100, '9f', 1, 0, 0, 0, 1, 0, 0, 0, 1)
    p.call('vg_print', (p.paint, p.data + 0x3000, 4., 4., 120., 120., R.randrange(64), p.data + 0x3100))

def glyphs(p, R):
    """a font whose glyphs are found by their number"""
    d, n = p.data, 6; bpp = R.choice([1, 2, 4, 8]); row = (6 * bpp + 7) // 8
    p.m.u.mem_write(d + 0x3400, bytes(R.getrandbits(8) for _ in range(row * 8 * n)))
    for i in range(n + 1): p.put(0x3200 + 12 * i, 'iBBbbi', i * row * 8, 6, 7 + i % 3, i % 2, -8, 40 + i * 3 if i < n else -1)
    p.put(0x3000, 'iiIIIiIIBBBBII', row * 8 * n, 0, d + 0x3400, d + 0x3400, 0, row * 8 * n, d + 0x3400, 0, 7, 10, 8, bpp, 0, d + 0x3200)
    p.call('bind_font', (d + 0x3000,)); ids = [40 + 3 * R.randrange(n) for _ in range(R.randrange(1, 9))]; p.put(0x3100, '%di' % len(ids), *ids)
    p.call('print_indexed', (d + 0x3100, len(ids), R.randrange(-5, 60), R.randrange(0, 110), R.getrandbits(32)))
    p.call('print_char_indexed', (ids[0], R.randrange(120), R.randrange(120), 0xffffffff))
    p.call('string_indexed_get_bbox', (d + 0x3100, len(ids), d + OUT, d + OUT + 4, 0))

def rings(p, R):
    f = lambda a, b: round(R.uniform(a, b), 2)
    p.call('vg_paint_set_type', (p.paint, 0)); p.call('vg_paint_set_paint_color', (p.paint, R.choice([0xff40c0ff, 0x8040c0ff])))
    p.call('vg_paint_set_opacity', (p.paint, 1.)); p.call('vg_stroke_set_width', (f(.3, 30),)); p.call('vg_set_quality', (R.randrange(3),)); p.call('vg_set_blend', (0x501,))
    a = R.choice([0., 90., 180., f(-400, 400)])
    p.add('vg_draw_ring', f(20, 100), f(20, 100), f(1, 70), a, a + R.choice([0., 90., 360., f(-400, 400), f(0, 3)]), p.paint)
    p.add('vg_draw_ring', 64., 64., f(-3, 20), 0., f(1, 360), p.paint)

def numbers(p, R):
    f, o = lambda a=-9, b=9: round(R.uniform(a, b), 3), p.data + OUT
    for _ in range(12): p.add('texture_size', R.choice([1, 2, 4, 6, 8, 9, 11, 12, 18, 22, 23, 38, 39, 42, 44]), R.choice([0, 1, 4, 16, 17, 32, 64]), R.randrange(1, 300), R.randrange(1, 300))
    q = [f() for _ in range(8)]
    if R.random() < .4: q = [0., 0., 5., 0., 5., 5., 0., 5.]
    p.add('mat3x3_square_to_quad', *q, o); p.add('mat3x3_quad_to_rect', 30, 50, *q, o + 40)
    p.put(0x3000, '16f', *[f() for _ in range(16)]); p.call('mat4x4_copy', (o + 80, p.data + 0x3000)); p.call('mat4x4_mul', (o + 144, o + 80, p.data + 0x3000))

def arcs(p, R):
    f = lambda a, b: round(R.uniform(a, b), 2)
    p.call('set_blend', (1, 0, -1, -1)); p.call('set_raster_color', (R.getrandbits(32) | 0xff000000,)); p.call('enable_aa', [R.randrange(2) for _ in range(4)])
    v = (f(10, 110), f(10, 110), f(0, 60), f(0, 30)); k = R.randrange(4)
    if k == 0: p.call('raster_stroked_circle', v)
    if k == 1: p.call('raster_stroked_circle_aa', v)
    a = f(-360, 360); b = R.choice([a, a + 90, a + 360, f(-360, 720)])
    if k == 2: p.call('raster_stroked_arc_aa', (*v, a, b))
    if k == 3: p.call('raster_stroked_arc_aa_mask', (*v, a, b, R.randrange(16)))
    p.call('enable_aa', (0, 0, 0, 0)); p.call('draw_rounded_rect_aa', (f(-5, 60), f(-5, 60), f(0, 80), f(0, 80), f(-2, 50), f(0, 20), 0xff8040c0))

def dashes(p, R):
    """every shape with every rule while a dash pattern is set, and after it"""
    f = lambda a, b: round(R.uniform(a, b), 1)
    style = R.randrange(3); rule = R.randrange(3); kind = R.choice(['draw_rect', 'draw_rounded_rect', 'draw_circle', 'draw_ellipse', 'draw_line'])
    # without pattern the original runs a program here that it has not loaded
    if p.chip == 'h7s7' and style != 1 and rule == 2 and kind in ('draw_rounded_rect', 'draw_ellipse'): rule = 1
    a = {'draw_rect': (f(0, 60), f(0, 60), f(5, 60), f(5, 60)), 'draw_rounded_rect': (f(0, 60), f(0, 60), f(5, 60), f(5, 60), f(0, 20), f(0, 20)),
         'draw_circle': (f(30, 90), f(30, 90), f(3, 60)), 'draw_ellipse': (f(30, 90), f(30, 90), f(3, 60), f(3, 60)), 'draw_line': (f(0, 128), f(0, 128), f(0, 128), f(0, 128))}[kind]
    p.call('vg_paint_set_type', (p.paint, 0)); p.call('vg_paint_set_paint_color', (p.paint, R.choice([0xff40c0ff, 0x8040c0ff])))
    p.call('vg_stroke_set_width', (f(.3, 12),)); p.call('vg_set_quality', (R.randrange(3),)); p.call('vg_set_blend', (0x501,))
    p.put(0x3000, '2f', f(1, 9), f(1, 9)); p.call('vg_stroke_set_dash_pattern', (p.data + 0x3000, 2) if style else (0, 0)); p.call('vg_stroke_set_dash_phase', (f(0, 9),))
    if style == 2: p.call('vg_set_fill_rule', (0,)); p.call('vg_draw_circle', (90., 90., 20., 0, p.paint)); p.call('vg_stroke_set_dash_pattern', (0, 0))
    p.call('vg_set_fill_rule', (rule,)); p.add('vg_' + kind, *a, 0, p.paint)
    p.call('vg_stroke_set_dash_pattern', (0, 0))

def boxes(p, R):
    """a path with a box that is larger than needed, under a matrix. With one that is too small the original cuts a pixel later"""
    f = R.uniform; a = R.choice([0, f(-.5, .5), f(-.5, .5)]); s = f(.4, 1.8); closed = R.random() < .5
    p.call('vg_paint_set_type', (p.paint, 0)); p.call('vg_paint_set_paint_color', (p.paint, 0xff40c0ff)); p.call('vg_set_blend', (0x501,)); p.call('vg_set_quality', (R.randrange(3),))
    p.put(0x3000, '6B', 1, 7, 5, 2, 4, 0); p.put(0x3010, '11f', *[round(f(0, 128), 1) for _ in range(11)])
    p.put(0x3040, '4f', *R.choice([[f(-90, 0), f(-90, 0), f(128, 200), f(128, 200)], [0, 0, 128, 128]]))
    p.put(0x3050, '9f', s, a, f(-60, 60), R.choice([-a, 0, .3]), s * R.choice([1, 1.3]), f(-60, 60), 0, 0, 1)
    p.call('vg_path_set_shape_and_bbox', (p.path, 5 + closed, p.data + 0x3000, 11, p.data + 0x3010, p.data + 0x3040)); p.call('vg_path_set_matrix', (p.path, p.data + 0x3050))
    p.call('vg_set_fill_rule', (R.choice([1, 2]),)); p.add('vg_draw_path', p.path, p.paint); p.call('vg_path_clear', (p.path,))

def fonts(p, R):
    """bitmap fonts made from the vector font. Below 8192 bytes, here size 75, the original does not return"""
    m = p.m; p.call('vg_bind_font', (m.sym['vfont'],)); f = p.call('vg_generate_raster_font', (R.randrange(75, 99), 0))
    if f:
        w = m.words(f, 11); p.result.append((w[0], *w[7:9], *m.words(m.words(w[4], 3)[2], 12)))
        p.call('bind_font', (f,)); m.u.mem_write(p.data + 0x3000, b'AB\nA\0'); p.call('print', (p.data + 0x3000, 2, 2, 124, 124, 0xff00ffff, 0))
        p.call('cl_submit', (m.sym['CL'],)); p.result.append(bytes(m.u.mem_read(w[2], w[0]))); p.call('vg_destroy_raster_font', (f,))
        p.call('cl_rewind', (m.sym['CL'],)); p.call('cl_bind', (m.sym['CL'],))
    else: p.result.append(0)

def registers(p, R):
    """functions that only write registers. The blocks of counters do not answer in the simulator, so they are not read"""
    f = lambda: R.choice([0., .25, 1., -3.25, R.uniform(-9, 9)]); n = lambda b: R.getrandbits(b)
    calls = {'brk_enable': (), 'brk_disable': (), 'brk_continue': (), 'brk_add': (), 'ext_hold_assert': (n(3), n(1)), 'ext_hold_assert_imm': (n(2),),
             'setLoadCtrlReg': (n(32),), 'set_burst_size': (n(9), n(9)), 'set_clip2': (R.randrange(-9, 50), R.randrange(-9, 50), n(7), n(7)),
             'enable_tiling_2x2': (n(1),), 'set_const_reg_half': (n(2), n(2), f()), 'set_const_reg_single': (n(2), n(2), f()), 'set_bypass_reg': (n(20), n(20)),
             'set_depth_ctrl': (n(8),), 'set_depth_range': (f(), f()), 'set_depth_imm': [n(32) for _ in range(6)], 'set_interrupt_ctrl_imm': (0,),
             'ocd_clear': (), 'ocd_start': (), 'ocd_stop': (), 'ocd_write': (n(4), n(32)), 'ocd_read_hi': (), 'ocd_read_lo': (), 'checkGPUPresence': ()}
    for name in R.sample(sorted(calls), 6):
        at = len(p.m.log); value = p.call(name, calls[name])
        if name in ('brk_add', 'enable_tiling_2x2', 'ocd_read_hi', 'ocd_read_lo', 'checkGPUPresence'): p.result.append((name, value))
        p.result.append((name, p.m.log[at:]))                       # what the CPU writes
    p.call('cl_submit', (p.m.sym['CL'],))                           # and what the GPU reads from the list
    p.m.sim.pgx_sim_read.restype = ctypes.c_uint32
    p.result.append([hex(p.m.sim.pgx_sim_read(r)) for r in (0x080, 0x08c, 0x0e8, 0x0f8, 0x138, 0x13c, 0x158, 0x15c, 0x1e4, 0x1e8, 0x1f0, 0x204, 0x208, 0x20c, 0x2f4, 0x2f8)])
    # the original switches the second clip rectangle off after some vector graphics
    p.call('cl_rewind', (p.m.sym['CL'],)); p.call('cl_bind', (p.m.sym['CL'],)); p.call('set_clip2', (0, 0, 0x7fff, 0x7fff)); p.call('cl_submit', (p.m.sym['CL'],))
    p.call('enable_tiling_2x2', (0,)); p.call('cl_rewind', (p.m.sym['CL'],)); p.call('cl_bind', (p.m.sym['CL'],))

def depth(p, R):
    """the third texture as a depth buffer, and the state that clearing it leaves"""
    p.call('set_blend', (1, 0, -1, -1)); p.call('bind_depth_buffer', (p.source, 64, 64)); p.call('clear_depth', (R.getrandbits(32),))
    p.call('raster_rect', (5, 5, 30, 30)); p.result.append(bytes(p.m.u.mem_read(p.source, 16384)))

KINDS = [registers, depth, lists, triangles, texts, glyphs, rings, numbers, arcs, dashes, boxes, fonts]

def main():
    args = arguments(__doc__, 3); first, count = (int(x) for x in args[3:5]) if len(args) > 4 else (0, 40)
    programs = Direct(args[0], args[2], True), Direct(args[1], args[2], False)
    bad, few = {}, 0
    for kind in KINDS:
        for seed in range(first, first + count):
            if seed % 50 == 0 and seed > first: # the vendor library does not free everything
                programs = Direct(args[0], args[2], True), Direct(args[1], args[2], False)
            r = []
            for p in programs: p.begin(); kind(p, random.Random(seed)); r.append(p.end())
            a, b = r
            if a != b:
                pixels = sum(a[0][i:i + 4] != b[0][i:i + 4] for i in range(0, 65536, 4))
                if pixels <= 20 and a[1:] == b[1:]:
                    few += 1
                    if 'SHOW' in os.environ: print(kind.__name__, seed, pixels, 'pixels')
                    continue
                bad.setdefault(kind.__name__, []).append((seed, pixels, *(n for n, x, y in zip(('results', 'memory', 'vg error', 'error'), a[1:], b[1:]) if x != y)))
    for name, l in bad.items(): print('%s: %d of %d different, first' % (name, len(l), count), l[:5])
    print('%s: %d comparisons, %d different, %d more in up to 20 pixels' % (args[2], count * len(KINDS), sum(map(len, bad.values())), few))
    sys.exit(bool(bad))

if __name__ == '__main__': main()
