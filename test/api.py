# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""Calls every function of the headers with good and bad arguments (null pointers, sizes of 0, negative and huge numbers)
with picogfx and with the vendor library. Each trial begins with a new program state and ends with a few drawings that show
what the function has left behind. Results, errors, memory and picture have to be the same.

    python test/api.py ELF_PICOGFX ELF_VENDOR h7s7|u5g9 [FIRST COUNT [NAME ...]]          after test/build.sh

SHOW=1 in the environment prints the calls of each trial with a difference.

A call that makes the original crash or run forever is left out."""
import ctypes, glob, os, random, re, struct, sys
from unicorn import UcError
from compare import CONFIG, HERE, RAM, RAMSIZE, Machine, arguments

HEADERS = 'pgx.h', 'pgx_filter.h', 'pgx_font.h', 'pgx_raw.h', 'pgx_vg.h'
DATA, OUT, LIMIT = 0x38000, 0x3a000, 3_000_000
# what the platform provides, what stops or restarts the library, and what direct.py compares
HUGE = 'HUGE' in os.environ         # also numbers beyond the range of the GPU, where the original draws whatever is left after an overflow
ROM, ROMSIZE = 0x08000000, 4 << 20
SKIP = re.compile(r'sys_init|wait_irq|reg_read|reg_write|buffer_|host_|mutex_|rb_|ocd_|malloc|virt2phys|phys2virt|free$|^init$|cl_|get_context|vg_get_lut|vg_get_stencil|get_sw_device')

END = re.compile('blit_(sharpen|ycbcr_to|gamma|debayer)')

def prototypes():
    """name: (type of the result, [(type, name) of the arguments])"""
    found = {}
    for h in HEADERS:
        text = re.sub(r'/\*.*?\*/', '', open(os.path.join(HERE, '..', 'include', h), encoding='utf-8').read(), flags=re.S)
        for m in re.finditer(r'^(?!static|#|typedef|extern)([\w ]+[ *]+)pgx_(\w+)\(([^;{]*?)\)(?:[^;{)]*|\s*PGX_OLD\([^)]*\));', text, flags=re.M):
            if m[1].strip() == '' or 'define' in m[1]: continue
            args = [] if m[3].strip() == 'void' else [re.match(r'(.*?)(\w+)(\[\d+\])?$', re.sub(r'\s+', ' ', a.strip())) for a in re.split(r',(?![^()]*\))', m[3])]
            if None in args or any('(' in a[1] for a in args): continue
            found[m[2]] = m[1].strip(), [(a[1].strip().replace('const ', '') + (a[3] and '*' or ''), a[2]) for a in args]
    return found

class Fresh(Machine):
    """starts from the beginning in no time"""
    def __init__(self, elf, chip, own):
        super().__init__(elf, chip, os.path.join(HERE, '..', 'build', 'pgx_sim.dll'))
        self.chip, self.prefix = chip, 'pgx_' if own else 'nema_'
        self.target = self.sym['test_mem']; self.data = self.target + DATA
        self.start(); self.image = ctypes.string_at(self.base, RAMSIZE); self.handles = self.path, self.paint, self.grad
    def go(self, name, *args):
        return self.call(self.prefix + name, *[x for x in args if not isinstance(x, float)], fl=[x for x in args if isinstance(x, float)][:16])
    flash = None
    def start(self):
        if self.call('t_init'): sys.exit('t_init failed')
        cl = self.sym['CL']
        self.go('cl_bind', cl); self.call('test_reset'); self.go('vg_init', 128, 128)
        self.path, self.paint, self.grad = (self.go('vg_%s_create' % n) for n in ('path', 'paint', 'grad'))
        put = lambda at, form, *v: self.u.mem_write(self.data + at, struct.pack('<' + form, *v))
        put(0, '9f', 1, 0, 6, .1, .9, -3, 0, 0, 1); put(0x40, '6B', 1, 2, 2, 7, 2, 0); put(0x50, '14f', 20, 12, 100, 30, 80, 105, 70, 80, 50, 120, 20, 90, 30, 60)
        put(0x90, '3f', 0, .4, 1); put(0xa0, '12f', 255, 0, 0, 255, 0, 200, 90, 255, 0, 0, 255, 255)
        at = self.target + 0x14000; put(0xe0, 'iiIIHHiIBB', 16384, 0, at, at, 64, 64, 256, 0, 1, 0)
        at = self.target + 0x19000; put(0x110, 'iiIIHHiIBB', 4096, 0, at, at, 64, 64, 64, 0, 8, 0)
        at = self.target + 0x10000; put(0x200, 'iiIIHHiIBB', 1024, 0, at, at, 256, 1, 1024, 0, 1, 0)
        put(0x140, '4f', 3, 5, 9, 2); put(0x160, '12s', b'AB A\nBA\0'); put(0x180, '4f', 0, 0, 128, 128); put(0x1a0, '6i', 65, 66, 32, 65, 66, 65)
        put(0x240, '16f', *[1, 0, 0, 5, 0, 1, .2, 7, 0, 0, 1, 0, 0, .001, 0, 1]); put(0x280, '16f', *[2, 0, 0, 5, 0, .5, 0, 7, 0, .3, 1, 0, 0, 0, 0, 1])
        put(0x2000, '256i', *[i * 37 % 64 for i in range(256)])
        self.go('vg_path_set_shape', self.path, 5, self.data + 0x40, 12, self.data + 0x50)
        self.go('vg_paint_set_type', self.paint, 0); self.go('vg_paint_set_paint_color', self.paint, 0xff40c0ff)
        self.go('vg_grad_set', self.grad, 3, self.data + 0x90, self.data + 0xa0)
        self.go('vg_paint_set_tex', self.paint, self.data + 0xe0); self.go('vg_paint_set_grad_linear', self.paint, self.grad, 10., 15., 90., 80., 0)
        self.go('vg_paint_set_type', self.paint, 0); self.go('vg_bind_font', self.sym['vfont'])
        for unit, a in (1, 0x14000), (2, 0x10000): self.go('bind_tex', unit, self.target + a, 64, 64, 1, 256, 1)
        self.go('set_blend', 1, 0, -1, -1); self.go('set_raster_color', 0xff30c040)
    def again(self):
        ctypes.memmove(self.base, self.image, RAMSIZE)
        if self.flash is None: self.flash = bytes(self.u.mem_read(ROM, ROMSIZE))
        self.u.mem_write(ROM, self.flash); self.u.mem_write(0x30000000, bytes(1 << 20))        # faulty calls write there as well
        self.sim.pgx_sim_reset(CONFIG[self.chip][0], self.memfn); self.log.clear()
        self.start()


def argument(R, kind, name, function, bad):
    """a value as a function of the machine, since addresses differ"""
    at = lambda offset: lambda m: m.data + offset
    if 'HANDLE' in kind:
        n = ['PATH', 'PAINT', 'GRAD'].index(re.search('PATH|PAINT|GRAD', kind)[0])
        return (lambda m: 0) if bad else lambda m: (m.path, m.paint, m.grad)[n]
    if '*' in kind or 'matrix' in kind or kind == 'pgx_buffer_t':
        if kind == 'pgx_buffer_t': return None
        if bad: return lambda m: 0
        if 'matrix4x4' in kind: return at(0x240 if name in ('m', 'mvp', 'm_l') else 0x280)
        if 'matrix' in kind or '[9]' in kind or name == 'm': return at(0)
        if 'vg_font' in kind: return lambda m: m.sym['vfont']
        if 'font' in kind:
            bits = R.choice([1, 2, 4, 8])
            return lambda m: m.call('make_font', bits)
        if 'img_obj' in kind: return at(0x200 if 'palette' in name else 0x110 if 'mask' in name or 'indices' in name else 0xe0)
        if name == 'histogram': return at(0x2000)
        if 'color_var' in kind: return at(0xa0 + 16 * int(name[-1]) if name[-1].isdigit() else 0xa0)
        if 'char' in kind: return at(0x160)
        if kind.startswith('int') and 'ids' in name: return at(0x1a0)
        if name == 'seg': return at(0x40)
        if name == 'stops': return at(0x90)
        if name == 'bbox': return at(0x180)
        if name == 'dash_pattern': return at(0x140)
        if name in ('data', 'vertices', 'corners') and 'clip' not in function: return at(0x50)
        if name == 'buffer': return lambda m: m.sym['tsvg_data'] if 'tsvg_data' in m.sym else None
        if name == 'words': return at(0x1a0)
        if name == 'segs': return lambda m: m.data + 0x3000
        if name == 'data': return lambda m: m.data + 0x3800
        spot = OUT - DATA + 4 * (sum(name.encode()) % 64)
        return at(spot)
    if kind == 'float':
        huge = [5000., 40000., 1e9, -1e9] if HUGE and not re.search('sin|cos|tan|rotate|ez_', function) else []
        if bad and name == 'step': v = R.choice([-.25, 1.25, 0., 1.])
        elif bad: v = R.choice([0., -1., 1e-9, 1., 360., -360., 1500., -400., *huge])
        elif name in ('step', 'p', 'opacity'): v = R.choice([0., 1., round(R.random(), 2)])
        elif name in ('f', 'x', 'y') and R.random() < .2: v = round(R.uniform(-3, 3), 2)
        elif name.startswith(('w', 'dw')) and len(name) < 4: v = round(R.uniform(.8, 1.3), 2) if name[-1].isdigit() else round(R.uniform(1, 40), 1)
        elif 'angle' in name or 'degree' in name: v = round(R.uniform(-400, 400), 1)
        elif name in ('sx', 'sy', 'shx', 'shy', 's'): v = round(R.uniform(-2, 2), 2)
        else: v = round(R.uniform(1, 110), R.randrange(3))
        return lambda m: struct.unpack('f', struct.pack('f', v))[0]
    if name == 'type' and function == 'vg_paint_set_type': v = R.choice([0, 0, 1, 2, 5, 9])      # kinds of gradients share their numbers in one library and not in the other
    elif bad and 'tex_t' in kind or name == 'texid': v = R.choice([1, 2, *([-1, -1] if name == 'fg_tex' or name == 'bg_tex' else [])])
    elif bad and name == 'seg_size': v = R.choice([0, 1])
    elif bad and ('blend' in name or name == 'rotation' or name in ('width', 'height') and function.endswith('_size')): v = R.choice([0, 1])
    elif bad and name == 'stops_count': v = R.choice([0, -1, 33, 300])     # with the last stop before 1 the original leaves its table bound as the target
    elif bad and name in ('w', 'h') and re.search('yuv|hist', function): v = R.choice([0, 1, 2, 5, 9, 300])      # their textures would have a negative size
    elif bad: v = R.choice([0, -1, 1, 2, 5, 9, 300, -40, 1500, *([40000, -40000, 0x7fffffff, 0x80000000, 0x01000000] if HUGE else [])])
    elif name in ('low', 'high') and 'contrast' in function: v = {'low': R.randrange(100), 'high': R.randrange(118, 256)}[name]        # with less than 18 between them the original overruns its program
    elif name.endswith('_plane') or name in ('image', 'map'): return lambda m: 0 if bad and name[0] != 'y' and name != 'image' else m.target + {'y': 0x14000, 'u': 0x19000, 'v': 0x15000}.get(name[0], 0x14000)
    elif 'addr' in name: return lambda m: m.target + (0x14000 if 'palette' not in name else 0x10000)
    elif 'format' in name or 'format' in kind: v = R.choice([1, 1, 0, 4, 8, 9])
    elif 'tex_t' in kind: v = {'dst_tex': 0, 'bg_tex': R.choice([-1, 2, -1]), 'fg_tex': R.choice([1, 1, -1])}.get(name, 1 if name in ('initial', 'left', 'up', 'texid') else 2)
    elif 'tex_mode' in kind or name == 'sampling_mode': v = R.choice([0, 1, 4, 8, 12])
    elif 'color' in name or 'rgba' in name or name == 'fg_col': v = R.choice([0xff2080c0, 0x8060c030, R.getrandbits(32)])
    elif 'blend' in name: v = R.choice([1, 0x501, 0x504, 0x700])
    elif name == 'stride': v = R.choice([-1, 256, 256, -256 if bad else -1]) if 'bind' in function else 8
    elif name in ('ch',): v = R.choice([65, 66, 32, 0x42])
    elif name == 'align': v = R.randrange(64)
    elif name == 'seg_size': v = R.randrange(1, 6)
    elif name == 'data_size': v = 12 if 'clip' not in function else 2048
    elif 'segs_size' in name: v = 1024
    elif 'size' in name and 'dash' in name: v = R.randrange(0, 5)
    elif name in ('stops_count', 'num_vertices', 'n', 'count'): v = 3 if name == 'stops_count' else R.randrange(1, 4) if name != 'num_vertices' else R.randrange(3, 7)
    elif name == 'id_count': v = R.randrange(1, 7)
    elif name in ('width', 'height', 'tex_width', 'tex_height'): v = R.choice([64, 64, 32, 50, 128])
    elif name == 'size': v = R.randrange(75, 90)
    elif name == 'pool': v = 0
    elif name in ('effect',): v = R.randrange(0, 13)
    elif name in ('w', 'h', 'max_w') or name[:1] in 'xywhr' and len(name) < 4: v = R.randrange(1, 120)
    elif name.endswith('fx'): v = R.randrange(0, 128 << 16)
    elif name.startswith('v') and len(name) == 2: v = R.randrange(4)
    elif 'cull' in kind: v = R.randrange(4) << 28
    elif name.startswith(('dst_', 'src_')): v = R.randrange(1, 60)
    else: v = R.randrange(0, 4)
    return lambda m: v & 0xffffffff


PROBES = [[('fill_rect', 90, 3, 30, 9, 0xff00ffff)], [('set_blend', 0x501, 0, 1, -1), ('blit', 50, 60)], [('vg_draw_path', 'path', 'paint')],
          [('set_blend', 1, 0, 1, -1), ('blit_rect_fit', 3, 80, 40, 40)], [('vg_draw_circle', 64., 64., 20., 0, 'paint')], [('raster_rect', 4, 4, 20, 20)], [('vg_draw_rect', 10., 70., 60., 20., 0, 'paint')]]

def trial(m, steps, probe, limit=LIMIT):
    m.again(); results = []; errors = m.stats().errors
    m.u.mem_write(m.target + OUT, bytes(512))
    # what has no value after the start, so that the original would use whatever the GPU holds
    m.go('set_matrix', m.data); m.go('set_gradient', 200., 40., 90., 255., .5, -.3, .7, -.2, -.4, .6, .1, -.5); m.go('raster_triangle_f', -30., -30., -20., -30., -30., -20.)
    for name, kind, args in steps:
        values = [a(m) for a in args]
        r = m.call(m.prefix + name, *[v for v in values if not isinstance(v, float)], fl=[v for v in values if isinstance(v, float)][:16], limit=limit)
        if kind == 'float': results.append((name, struct.pack('<f', m.fret())))
        elif '*' in kind or 'HANDLE' in kind: results.append((name, r != 0))
        elif kind != 'void': results.append((name, r))
        results.append([m.go('vg_get_error'), m.go('get_error')])
    read = lambda at, n: bytes(m.u.mem_read(m.data + at, n)); middle = read(0, 0xe0) + read(0x140, 0xc0) + read(0x240, 0xc0)             # without addresses
    middle += bytes(m.u.mem_read(m.target + OUT, 512))
    if steps and steps[0][0] == 'reinit': m.go('cl_bind', m.sym['CL']); m.go('bind_dst_tex', m.target, 128, 128, 1, 512)
    if probe and probe[0][0].startswith('vg') and m.chip == 'h7s7':                                                  # the original clears its stencil with smooth edges then, and see main()
        m.go('enable_aa', 0, 0, 0, 0); m.go('debug_overdraws', 0)
        if 'path' not in probe[0][0]: m.go('vg_set_fill_rule', 1)
    if probe and probe[0][0].startswith('vg'): m.go('tri_cull', 0); m.go('enable_gradient', 0)        # the original loses parts of its own shapes with these
    for name, *args in probe: m.go(name, *[getattr(m, a) if isinstance(a, str) else a for a in args])
    results.append([m.go('vg_get_error'), m.go('get_error')])
    m.go('cl_submit', m.sym['CL'])
    return results, middle, bytes(m.u.mem_read(m.target, 65536)), m.stats().errors != errors

BEFORE = {'vg_draw': ['vg_set_fill_rule', 'vg_stroke_set_width', 'vg_paint_set_type', 'vg_paint_set_grad_linear', 'vg_set_quality', 'vg_set_blend', 'vg_set_global_matrix', 'vg_stroke_set_dash_pattern', 'vg_stroke_set_cap_style', 'vg_paint_set_opacity', 'vg_path_set_matrix', 'vg_handle_large_coords', 'vg_set_mask', 'vg_masking', 'set_clip'],
          'vg_p': ['vg_set_font_size', 'vg_set_fill_rule', 'vg_set_global_matrix', 'vg_bind_font'], 'print': ['bind_font'], 'string': ['bind_font'], 'font_': ['bind_font'],
          'raster': ['enable_aa', 'set_blend', 'enable_gradient', 'set_gradient', 'tri_cull', 'set_clip'], 'blit': ['set_blend', 'bind_src_tex', 'set_clip'], 'draw': ['enable_aa', 'set_clip', 'tri_cull'], 'fill': ['enable_aa', 'set_clip', 'tri_cull']}

def main():
    args = arguments(__doc__, 3); first, count = (int(x) for x in args[3:5]) if len(args) > 4 else (0, 20)
    own, vendor = Fresh(args[0], args[2], True), Fresh(args[1], args[2], False)
    global FONT
    table = {n: p for n, p in prototypes().items() if not SKIP.search(n) and 'nema_' + n in vendor.sym and 'pgx_' + n in own.sym}
    names = args[5:] or sorted(table)
    bad, trials, left, few = {}, 0, {}, 0

    def step(R, name, bad_one):
        kind, parameters = table[name]; values = [argument(R, k, n, name, bad_one == i or bad_one == -2 and R.random() < .3) for i, (k, n) in enumerate(parameters)]
        return None if None in values else (name, kind, values)

    for name in names:
        n = len(table[name][1])
        for seed in range(first, first + count):
            R = random.Random('%s %d' % (name, seed))
            which = -1 if seed % 3 == 0 or 'frag' in name or 'raster_font' in name or not n else seed // 3 % n if seed % 3 == 1 else -2
            steps = []
            for start, options in BEFORE.items():
                if name.startswith(start): steps += [step(R, o, -1) for o in R.sample([o for o in options if o in table and ('tsvg' not in name or o != 'vg_masking')], min(R.randrange(3), len(options)))]
            steps.append(step(R, name, which))
            if R.random() < .2: steps.append(step(R, name, -1))
            if args[2] == 'h7s7' and name.startswith('vg_draw'):       # round shapes with the non-zero rule run a program there that the original never loads
                steps = [('vg_set_fill_rule', 'void', [lambda m: 1])] + [s for s in steps if not s or s[0] != 'vg_set_fill_rule']
            if 'destroy' in name: steps = steps[:1]                    # and nothing uses it afterwards
            if None in steps: left[name] = 'structure'; continue
            probes = [p for p in PROBES if p[0][0].startswith('vg')] if name.startswith('vg_') else PROBES       # vector graphics may leave another texture
            if 'ycbcr_to' in name: probes = [[('set_const_reg', 0, 0)] + p for p in probes]       # a value left in this register breaks the original's paths
            if END.search(name): probes = [[('set_blend', 1, 0, 1, -1)] + p for p in probes]     # the original leaves half a program behind
            if name == 'reinit': probes = [p for p in probes if 'path' not in p[0][0]]      # the original has no stencil afterwards
            if name == 'enable_depth' and args[2] == 'h7s7': probes = [p for p in probes if 'path' not in p[0][0]]     # there the original then loses the smooth edges of paths
            if name == 'set_const_reg': probes = [p for p in probes if 'path' not in p[0][0]]       # the original expects 0 in constant 0 there and fills the whole box
            if 'grad_set' in name or 'tsvg' in name: probes = [p for p in probes if p[0][0].startswith('vg')]
            probe = PROBES[0] if 'destroy' in name else R.choice(probes); trials += 1
            try: b = trial(vendor, steps, probe)
            except (UcError, RuntimeError) as e: left[name] = left.get(name, 0) + 1 if isinstance(left.get(name, 0), int) else 1; continue
            try: a = trial(own, steps, probe, 4 * LIMIT)
            except (UcError, RuntimeError) as e: bad.setdefault(name, []).append((seed, 'crash', str(e)[:60])); continue
            pixels = sum(a[2][i:i + 4] != b[2][i:i + 4] for i in range(0, 65536, 4))
            what = [w for w, x, y in (('results', a[0], b[0]), ('memory', a[1], b[1])) if x != y] + (['list'] if a[3] and not b[3] and 'frag' not in name else [])
            if 'SHOW' in os.environ and (pixels or what):
                where = [i // 4 for i in range(0, 65536, 4) if a[2][i:i + 4] != b[2][i:i + 4]]; word = lambda t, i: t[2][4 * i:4 * i + 4].hex()
                print(name, seed, pixels, what, 'probe', probe, *[(s[0], [hex(v) if isinstance(v, int) else v for v in (f(vendor) for f in s[2])]) for s in steps], sep='\n   ')
                print('   x, y, picogfx, original:', [(i % 128, i // 128, word(a, i), word(b, i)) for i in where[:3] + where[len(where) // 2:][:2]], [(x, y) for x, y in zip(a[0], b[0]) if x != y][:2])
            if pixels > 20 or what: bad.setdefault(name, []).append((seed, pixels, *what))
            elif pixels: few += 1

    for name, l in bad.items(): print('%s: %d of %d different, first' % (name, len(l), count), l[:4])
    print('left out (the original crashes or does not return):', ', '.join('%s %s' % x for x in left.items()))
    print('%s: %d functions, %d trials, %d different, %d more in up to 20 pixels' % (args[2], len(names), trials, sum(map(len, bad.values())), few))
    sys.exit(bool(bad))

if __name__ == '__main__': main()
