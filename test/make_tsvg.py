# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""Makes test/tsvg_data.h: a TSVG file that uses every kind of table. HARDWARE.md, appendix B.4."""
import os, struct
class F(float): pass                    # float field
class B(int): pass                      # byte
class U(int): pass                      # 32 bits
class T(dict): pass                     # table: field number -> value
class V(list): pass                     # vector of floats, of U or of tables
out = bytearray(b'\0\0\0\0TSVG')
def align(n):
    while len(out) % n: out.append(0)
def put(o):
    """append an object and return its place; objects it refers to follow behind it"""
    if isinstance(o, T):
        n = max(o) + 1; at, size = {}, 4
        for k, v in sorted(o.items(), key=lambda e: isinstance(e[1], B)):
            at[k] = size; size += 1 if isinstance(v, B) else 4
        align(4)
        if (len(out) + 4 + 2 * n) % 4: out.extend(b'\0\0')
        vt = len(out); out.extend(struct.pack('<%dH' % (n + 2), 4 + 2 * n, size, *[at.get(k, 0) for k in range(n)]))
        t = len(out); out.extend(struct.pack('<i', t - vt) + bytes(size - 4)); align(4)
        for k, v in o.items():
            p = t + at[k]
            if isinstance(v, B): out[p] = v
            elif isinstance(v, F): out[p:p + 4] = struct.pack('<f', v)
            elif isinstance(v, U): out[p:p + 4] = struct.pack('<I', v)
            else: c = put(v); out[p:p + 4] = struct.pack('<I', c - p)
        return t
    align(4); t = len(out)
    if isinstance(o, (bytes, str)):
        b = o.encode() if isinstance(o, str) else o
        out.extend(struct.pack('<I', len(b)) + b + b'\0'); return t
    out.extend(struct.pack('<I', len(o)))
    if o and isinstance(o[0], T):
        s = len(out); out.extend(bytes(4 * len(o)))
        for i, v in enumerate(o): c = put(v); out[s + 4 * i:s + 4 * i + 4] = struct.pack('<I', c - s - 4 * i)
    else:
        for v in o: out.extend(struct.pack('<I', v) if isinstance(v, U) else struct.pack('<f', v))
    return t
def path(seg, data, m=None):
    x, y = data[0::2], data[1::2]; t = T({0: bytes(seg), 1: V(data), 3: V([min(x), min(y), max(x), max(y)])})
    if m: t[2] = V(m)
    return t
def paint(c=None, grad=None, width=None, opacity=None):
    t = T()
    if c is not None: t[1] = U(c)
    if grad: t[2] = grad
    if width: t[3] = F(width)
    if opacity: t[4] = F(opacity)
    return t or T({1: U(0xff000000)})
def document(drawings, matrix, width=128, height=128):
    """the whole file"""
    out[:] = b'\0\0\0\0TSVG'
    out[0:4] = struct.pack('<I', put(T({0: V(drawings), 1: F(width), 2: F(height), 3: V(matrix)}))); align(4)
    return bytes(out)

def main():
    stops = {8: V([0, .4, 1]), 9: V([U(0xff0000ff), U(0xff00ff00), U(0xffff4040)])}
    linear = T({0: F(5), 1: F(5), 2: F(45), 3: F(25), 7: B(0), 10: B(1), **stops})
    radial = T({4: F(95), 5: F(25), 6: F(25), 11: F(15), 7: B(0), 10: B(0), **stops})
    shapes = V([
        T({0: path([1, 2, 2, 2, 0], [5, 5, 55, 8, 45, 40, 10, 35]), 1: paint(0xffffffff, linear), 2: paint(0xffffffff, None, 2), 6: T({0: B(1), 1: B(0), 2: F(4)})}),
        T({4: T({0: B(3), 12: F(95), 13: F(25), 9: F(28), 10: F(18)}), 1: paint(0xffffffff, radial)}),
        T({4: T({0: B(1), 1: F(5), 2: F(48), 7: F(40), 8: F(25), 9: F(8), 10: F(8)}), 1: paint(0xff40c0ff, None, None, .5), 2: paint(0xff0080ff, None, 3)}),
        T({4: T({0: B(4), 12: F(75), 13: F(62), 11: F(14)}), 2: paint(0xffff80ff, None, 4), 6: T({0: B(0), 1: B(0), 3: V([6, 4]), 4: U(2), 5: F(3)})}),
        T({4: T({0: B(2), 3: F(98), 4: F(50), 5: F(120), 6: F(75)}), 2: paint(0xff80ff80, None, 6), 6: T({1: B(1)})}),
        T({0: path([1, 2, 2, 2, 2, 0], [20, 0, 32, 38, 0, 14, 40, 14, 8, 38], [1, 0, 60, 0, 1, 84, 0, 0, 1]), 1: paint(0xff30d0f0), 3: B(0)}),
        T({5: T({0: F(8), 1: F(115), 2: F(24), 3: 'AB'}), 1: paint(0xffffffff)}),
    ])
    data = document(shapes, [1, 0, 0, 0, 1, 0, 0, 0, 1])
    with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'tsvg_data.h'), 'w', newline='\n') as f:
        f.write('/* SPDX-License-Identifier: MIT */\n/* Copyright (c) 2026 Malte Langermann */\n/* made by make_tsvg.py */\nstatic const uint32_t tsvg_data[] = {\n')
        w = struct.unpack('<%dI' % (len(data) // 4), data)
        for i in range(0, len(w), 10): f.write('    ' + ', '.join('0x%08x' % x for x in w[i:i + 10]) + ',\n')
        f.write('};\n')

if __name__ == '__main__': main()
