# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""Looks for calls that reach code of the vendor library which no other test executes, and compares what they do.

    python test/search.py search ELF_VENDOR h7s7|u5g9 MISSING FOUND SEED SECONDS
    python test/search.py compare ELF_PICOGFX ELF_VENDOR h7s7|u5g9 FOUND          after test/build.sh

MISSING: a file with the addresses of instructions that have not been executed, one hexadecimal number per line. The search
changes random sequences of calls. It keeps those that execute something new, writes them to FOUND and changes them further.
test/found.jsonl has those that were found so far: one sequence per line, [[function, arguments ...] ...], where
["memory", offset, type, values ...] writes to memory, "@offset" is an address in there, and ["font", bits] binds a font."""
import json, os, random, re, struct, sys, time
from unicorn import UC_HOOK_CODE, UcError
import api
from api import LIMIT, OUT, Fresh, prototypes

PATH, VALUES, TEXT, MATRIX, IMAGE, DASH, FILE = 0x4000, 0x4100, 0x4800, 0x4a00, 0x4a40, 0x4a80, 0x5000      # from the start of the data
NEED = {0: 0, 1: 2, 2: 2, 3: 1, 4: 1, 5: 4, 6: 6, 7: 2, 8: 4, 9: 5}
STATE = [n for n in ('vg_set_fill_rule vg_stroke_set_width vg_stroke_set_cap_style vg_stroke_set_join_style vg_stroke_set_miter_limit vg_stroke_set_dash_phase vg_stroke_reset_dash_phase '
         'vg_paint_set_type vg_paint_set_opacity vg_paint_set_paint_color vg_set_quality vg_set_blend vg_handle_large_coords vg_paint_lock_tran_to_path set_clip set_clip_temp set_clip_pop '
         'vg_paint_set_grad_linear vg_paint_set_grad_radial vg_paint_set_grad_radial2 vg_paint_set_grad_conical vg_set_font_size set_blend vg_reset_global_matrix vg_masking enable_aa debug_overdraws '
         'enable_depth set_depth_ctrl bind_depth_buffer clear_depth enable_tiling vg_stroke_reset_dash_pattern bind_font set_raster_color enable_aa_flags').split()]
DRAW = ('vg_draw_path vg_draw_path vg_draw_path vg_draw_path vg_draw_line vg_draw_rect vg_draw_rounded_rect vg_draw_ellipse vg_draw_circle vg_draw_ring vg_draw_ring_generic vg_print vg_print vg_print_char vg_string_get_bbox '
        'vg_get_char_bbox vg_path_get_bbox vg_draw_tsvg print print_to_position string_get_bbox vg_generate_raster_font').split()

def number(R, size=1.):
    kind = R.randrange(10)
    if kind == 0: return R.choice([0., 1., -1., .5, 128., 64., 90., 180., 360., 1e-4, 1e-3])
    if kind == 1: return R.choice([511., -511., 1535., 1536., -512., 2000., -2000., 9000.]) * R.choice([1, 1, .5])
    if kind < 5: return float(R.randint(-20, 140)) * size
    return round(R.uniform(-30, 150), R.randrange(1, 4)) * size

def path(R):
    size = R.choice([1, 1, 1, 1, 10, 30, .05, 100]); seg, data = [], []
    if R.random() < .9: seg.append(R.choice([1, 1, 1, 17])); data += [number(R, size), number(R, size)]
    for _ in range(R.choice([0, 1, 1, 2, 3, 4, 6, 12])):
        kind = R.choice([0, 1, 2, 2, 3, 4, 5, 6, 7, 8, 9, 9, 10, 11]); code = kind | R.choice([0, 0, 16])
        if kind == 9:
            r = abs(number(R, size)); values = [r, R.choice([r, abs(number(R, size))]), R.choice([0., 0., 45., 90., number(R)])] + [number(R, size) for _ in range(2)]; code |= R.randrange(4) << 5
            if R.random() < .2 and len(data) > 1: values[3:] = data[-2:]
        elif kind in (10, 11): n = R.choice([0, 1, 2, 3, 5]); values = [float(2 * n)] + [number(R, size) for _ in range(2 * n)]
        else: values = [number(R, size) for _ in range(NEED[kind])]
        if R.random() < .1 and len(data) >= len(values) and kind < 9: values = data[len(data) - len(values):]
        seg.append(code); data += values
    if R.random() < .4: seg.append(0)
    if R.random() < .03: seg.append(R.choice([12, 13, 15, 0x80]))
    seg, data = seg[:200], data[:400]
    return [['memory', PATH, 'B', *seg], ['memory', VALUES, 'f', *data], R.choice([['vg_path_set_shape', 'path', len(seg), '@%d' % PATH, len(data), '@%d' % VALUES]] * 3
            + [['vg_path_set_shape_and_bbox', 'path', len(seg), '@%d' % PATH, len(data), '@%d' % VALUES, '@%d' % 0x180]])]

def matrix(R):
    m = R.choice([[1, 0, number(R), 0, 1, number(R), 0, 0, 1], [R.uniform(-2, 2), R.uniform(-2, 2), number(R), R.uniform(-2, 2), R.uniform(-2, 2), number(R), 0, 0, 1],
                  [R.choice([1, 2, .01, 0, 10, 50, -1]), 0, number(R), 0, R.choice([1, 2, .01, 0, 10, 50, -1]), number(R), 0, 0, 1],
                  [1, .2, 5, .1, 1, 7, R.uniform(-.005, .005), R.uniform(-.005, .005), 1]])
    return ['memory', MATRIX, 'f', *[float(x) for x in m]]

def text(R):
    parts = ['A', 'B', 'AB', 'BA', ' ', '  ', '\n', 'x', '\u00e4', '\u20ac', '\U0001f600', 'ABABABAB', '\t', '\r\n', 'AAAAAAAAAAAAAAAA', '0', '.']
    return ['memory', TEXT, 'B', *(''.join(R.choice(parts) for _ in range(R.randrange(0, 12))).encode() + b'\0')]

def value(R, kind, name, function):
    if 'HANDLE' in kind: return ['path', 'paint', 'grad'][['PATH', 'PAINT', 'GRAD'].index(re.search('PATH|PAINT|GRAD', kind)[0])] if R.random() < .97 else 0
    if 'vg_font' in kind: return 'vfont' if R.random() < .5 else 'vfont2'
    if 'pgx_font' in kind: return 0
    if 'matrix' in kind or '[9]' in kind: return '@%d' % MATRIX if R.random() < .6 else 0
    if 'img_obj' in kind: return '@%d' % R.choice([0xe0, 0x110])
    if 'char' in kind and '*' in kind: return '@%d' % TEXT
    if name == 'buffer': return '@%d' % FILE
    if 'dash_pattern' in name: return '@%d' % DASH
    if '*' in kind: return '@%d' % (OUT - api.DATA + 4 * (sum(name.encode()) % 64)) if R.random() < .95 else 0
    if kind == 'float':
        if 'width' in name or name == 'w' and 'print' in function: return R.choice([.3, 1., 1.5, 2., 5., 13., 40., 100., 0., number(R), number(R)])
        if name == 'opacity': return R.choice([1., .5, 1., 0., .99])
        if 'angle' in name: return R.choice([0., 90., 180., 270., 359., 360., 361., round(R.uniform(-800, 800), 1)])
        return number(R)
    if name == 'align': return R.randrange(64)
    if name == 'ch': return R.choice([65, 66, 32, 10, 0, 120])
    if name == 'type' and function == 'vg_paint_set_type': return R.choice([0, 0, 1, 2, 3, 4])
    if 'blend' in name: return R.choice([1, 0x501, 0x504, 0x104, 0x700, 0x104 | 1 << 27, 0x501 | 1 << R.randrange(20, 31)])
    if 'color' in name or 'rgba' in name: return R.choice([0xff2080c0, 0x8060c030, 0])
    if name == 'size': return R.choice([0, 5, 8, 12, 16, 24, 40, 80, 300, -12])
    if 'quality' in name: return R.randrange(8)
    if name in ('sampling_mode', 'mode') or 'tex_mode' in kind: return R.choice([0, 4, 8, 12])
    return R.choice([0, 0, 1, 1, 2, 3, 4, 5, 6, 7, 8, 16, 64, 100, 128, R.randrange(200), -1, -20])

class Search:
    def __init__(self, vendor, missing, table):
        self.m, self.table, self.hit, self.missing = vendor, table, set(), missing
        ranges = []
        for a in sorted(missing):
            if ranges and a - ranges[-1][1] <= 4: ranges[-1][1] = a
            else: ranges.append([a, a])
        for a, b in ranges: vendor.u.hook_add(UC_HOOK_CODE, lambda u, at, size, _: self.hit.add(at), begin=a, end=b)

    def one(self, R, name):
        kind, parameters = self.table[name]
        return [name, *[value(R, k, n, name) for k, n in parameters]]
    def random(self, R):
        steps = []
        if R.random() < .7: steps += path(R)
        if R.random() < .5: steps.append(matrix(R))
        if R.random() < .3: steps.append(['vg_path_set_matrix', 'path', '@%d' % MATRIX])
        if R.random() < .15: steps.append(['vg_set_global_matrix', '@%d' % MATRIX])
        if R.random() < .2: steps += [['memory', DASH, 'f', *[R.choice([1., 3., 8., 20., 90., 0., abs(number(R))]) for _ in range(6)]], ['vg_stroke_set_dash_pattern', '@%d' % DASH, R.randrange(7)]]
        if R.random() < .5: steps.append(text(R))
        if R.random() < .3: steps.append(['vg_bind_font', R.choice(['vfont', 'vfont2', 'vfont2', 0])])
        if R.random() < .2: steps.append(['font', R.choice([1, 2, 4, 8])])
        steps += [self.one(R, R.choice(STATE)) for _ in range(R.choice([0, 1, 2, 3, 5, 8]))]
        rest = steps[:]; R.shuffle(rest)
        if R.random() < .1: steps = rest
        for _ in range(R.choice([1, 1, 2, 3])): steps.append(self.one(R, R.choice(DRAW) if R.random() < .85 else R.choice(self.names)))
        return steps
    def change(self, R, steps, others):
        steps = json.loads(json.dumps(steps))
        for _ in range(R.choice([1, 1, 2, 4])):
            kind = R.randrange(9); at = R.randrange(len(steps)) if steps else 0
            if not steps or kind == 0: steps.insert(at, self.one(R, R.choice(STATE)))
            elif kind == 1 and len(steps) > 1: del steps[at]
            elif kind == 2: other = R.choice(others); steps[at:at] = other[:R.randrange(1, len(other) + 1)]
            elif kind == 3: steps[at:at] = path(R) if R.random() < .6 else [matrix(R)] if R.random() < .6 else [text(R)]
            elif kind == 4: steps.append(self.one(R, R.choice(DRAW)))
            else:                                               # a number
                s = steps[at]; places = [i for i in range(3 if s[0] == 'memory' else 1, len(s)) if not isinstance(s[i], str)]
                if not places: continue
                i = R.choice(places); v = s[i]
                if isinstance(v, float): s[i] = R.choice([number(R), v * R.choice([.5, 2, -1, 1.01, .99, 10, .1]), v + R.choice([1, -1, .5, 100, -100]), v])
                elif s[0] == 'memory': s[i] = R.choice([R.randrange(12), R.randrange(256), (v ^ 1 << R.randrange(8)) & 255])
                else: s[i] = R.choice([v + 1, v - 1, v ^ 1 << R.randrange(8), R.randrange(300), 0, -1]) if 'size' not in s[0] or s[0] == 'vg_set_font_size' else v
                if s[0] == 'vg_path_set_shape' and i in (2, 4): s[i] = v
        return steps[:60]

def resolve(m, x):
    if not isinstance(x, str): return x
    if x[0] == '@': return m.data + int(x[1:])
    return {'path': m.path, 'paint': m.paint, 'grad': m.grad, 'target': m.target}.get(x) or m.sym[x]

def play(m, steps, table, limit=LIMIT):
    """results, memory and picture after the calls"""
    m.again(); m.u.mem_write(m.target + OUT, bytes(512)); m.u.mem_write(m.data + PATH, bytes(0x2000)); results = []
    for name, *args in steps:
        if name == 'memory':
            at, form, *v = args
            try: b = struct.pack('<%d%s' % (len(v), form), *v)
            except (struct.error, OverflowError): continue
            m.u.mem_write(m.data + at, b); continue
        if name == 'font': m.go('bind_font', m.call('make_font', args[0])); continue
        values = [resolve(m, a) for a in args]
        r = m.call(m.prefix + name, *[v for v in values if not isinstance(v, float)], fl=[v for v in values if isinstance(v, float)][:16], limit=limit)
        kind = table[name][0] if name in table else 'void'
        results.append([name, m.fret() if kind == 'float' else r != 0 if '*' in kind or 'HANDLE' in kind else None if kind == 'void' else r, m.go('vg_get_error'), m.go('get_error')])
    memory = bytes(m.u.mem_read(m.target + OUT, 512))
    m.go('cl_submit', m.sym['CL'])
    return results, memory, bytes(m.u.mem_read(m.target, 65536))

def functions(*machines):
    return {n: p for n, p in prototypes().items() if not api.SKIP.search(n) and not any(k == 'pgx_buffer_t' or 'matrix4x4' in k for k, _ in p[1]) and all(m.prefix + n in m.sym for m in machines)}

def search(elf, chip, missing, found, seed, seconds):
    R = random.Random(seed); m = Fresh(elf, chip, False); table = functions(m)
    s = Search(m, {int(x, 16) for x in open(missing).read().split()}, table)
    global STATE, DRAW
    STATE = [n for n in STATE if n in table]; DRAW = [n for n in DRAW if n in table]; s.names = sorted(n for n in table if 'destroy' not in n and 'reinit' not in n)
    known, seen, end, tries = [s.random(R)], set(), time.time() + float(seconds), 0
    if os.path.exists(os.path.join(api.HERE, 'found.jsonl')): known += [json.loads(l) for l in open(os.path.join(api.HERE, 'found.jsonl'))]
    with open(found, 'w') as out:
        while time.time() < end:
            steps = s.random(R) if R.random() < .4 else s.change(R, R.choice(known[-60:] if R.random() < .6 else known), known)
            s.hit.clear(); tries += 1
            try: play(m, steps, table, LIMIT // 3)
            except (UcError, RuntimeError): continue
            except Exception as e: print(type(e), e, steps); continue
            new = s.hit - seen
            if not new: continue
            seen |= new; known.append(steps); out.write(json.dumps(steps) + '\n'); out.flush()
    print('%s seed %s: %d tries, %d kept, %d of %d instructions reached' % (chip, seed, tries, len(known) - 1, len(seen), len(s.missing)))
    json.dump(sorted(seen), open(found + '.seen', 'w'))

def compare(own, vendor, chip, found):
    a, b = Fresh(own, chip, True), Fresh(vendor, chip, False); table = functions(a, b); bad = count = 0
    for line, text_ in enumerate(open(found)):
        steps = json.loads(text_); count += 1
        try: y = play(b, steps, table)
        except (UcError, RuntimeError): continue
        try: x = play(a, steps, table, 4 * LIMIT)
        except (UcError, RuntimeError) as e: bad += 1; print('line %d: picogfx %s' % (line + 1, str(e)[:70])); continue
        pixels = sum(x[2][i:i + 4] != y[2][i:i + 4] for i in range(0, 65536, 4)); first = next((p for p in zip(x[0], y[0]) if str(p[0]) != str(p[1])), None)
        if pixels or first or x[1] != y[1]: bad += 1; print('line %d:' % (line + 1), pixels, 'pixels', first or '', 'memory' if x[1] != y[1] else '')
    print('%s: %d sequences, %d different' % (chip, count, bad)); return bad

if __name__ == '__main__':
    if len(sys.argv) < 6: sys.exit(__doc__)
    if sys.argv[1] == 'search': search(*sys.argv[2:])
    else: sys.exit(compare(*sys.argv[2:6]) != 0)
