#!/usr/bin/env python3
"""make-about-art.py -- write handoff/logo/about-art.h: the logo and the project's QR code, for the About window (PC only).

  python3 pc/make-about-art.py        after changing the logo (pc/render-logo.py first) or the address

The logo is 16 grey levels, run-length coded: a hex digit for the level, then a letter for the run (a = 1 ... z = 26)."""
import os
from PIL import Image
BASE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
URL = 'https://github.com/fredericogasparini/deckberry'

def qr(text):
    """A version 3-L QR code (29x29, up to 53 bytes, one block), mask 0, as rows of 0/1."""
    n, data_n, ec_n = 29, 55, 15
    raw = text.encode(); assert len(raw) <= 53
    bits = '0100' + format(len(raw), '08b') + ''.join(format(b, '08b') for b in raw)
    bits += '0' * min(4, data_n * 8 - len(bits)); bits += '0' * (-len(bits) % 8)
    data = [int(bits[i:i + 8], 2) for i in range(0, len(bits), 8)]
    data += [(0xEC, 0x11)[i % 2] for i in range(data_n - len(data))]
    exp, log, x = [0] * 512, [0] * 256, 1
    for i in range(255):
        exp[i] = exp[i + 255] = x; log[x] = i; x = x << 1 ^ (0x11D if x & 0x80 else 0)
    mul = lambda a, b: exp[log[a] + log[b]] if a and b else 0
    gen = [1]
    for i in range(ec_n):
        gen = [a ^ mul(b, exp[i]) for a, b in zip(gen + [0], [0] + gen)]
    rem = data + [0] * ec_n
    for i in range(data_n):
        k = rem[i]
        for j, g in enumerate(gen): rem[i + j] ^= mul(g, k)
    stream = ''.join(format(b, '08b') for b in data + rem[data_n:]) + '0' * 7
    m = [[None] * n for _ in range(n)]
    def put(r, c, v):
        if 0 <= r < n and 0 <= c < n: m[r][c] = int(v)
    for r0, c0 in ((0, 0), (0, n - 7), (n - 7, 0)):
        for r in range(-1, 8):
            for c in range(-1, 8):
                d = max(abs(r - 3), abs(c - 3)); put(r0 + r, c0 + c, d in (0, 1, 3))
    for r in range(-2, 3):
        for c in range(-2, 3): put(22 + r, 22 + c, max(abs(r), abs(c)) != 1)
    for i in range(8, n - 8): m[6][i] = m[i][6] = int(i % 2 == 0)
    fmt = 0b01000 << 10; v = fmt                     # level L, mask 0
    for i in range(14, 9, -1):
        if v >> i & 1: v ^= 0x537 << (i - 10)
    fmt = (fmt | v) ^ 0x5412; f = [fmt >> i & 1 for i in range(15)]
    for i in range(15):
        r = i if i < 6 else i + 1 if i < 8 else n - 15 + i; m[r][8] = f[i]
        c = n - 1 - i if i < 8 else 7 if i == 8 else 14 - i; m[8][c] = f[i]
    m[n - 8][8] = 1
    it = iter(stream); col = n - 1; up = True
    while col > 0:
        if col == 6: col -= 1
        for k in range(n):
            r = n - 1 - k if up else k
            for c in (col, col - 1):
                if m[r][c] is None: m[r][c] = int(next(it)) ^ ((r + c) % 2 == 0)
        up = not up; col -= 2
    return m

if __name__ == '__main__':
    logo = Image.open(BASE + '/handoff/logo/logo-492x70.png').convert('L'); w, h = logo.size
    px = [(v * 15 + 127) // 255 for v in logo.tobytes()]
    out, i = '', 0
    while i < len(px):
        k = i
        while k < len(px) and px[k] == px[i] and k - i < 26: k += 1
        out += '%x%c' % (px[i], 96 + k - i); i = k
    q = qr(URL)
    with open(BASE + '/handoff/logo/about-art.h', 'w') as f:
        f.write('/* Written by pc/make-about-art.py: the logo (level, run) and the QR code of %s. */\n' % URL)
        f.write('#define ABOUT_LOGO_W %d\n#define ABOUT_LOGO_H %d\n#define ABOUT_QR_N %d\n' % (w, h, len(q)))
        f.write('static const char about_logo[]=\n' + '\n'.join(' "%s"' % out[i:i + 116] for i in range(0, len(out), 116)) + ';\n')
        f.write('static const unsigned about_qr[ABOUT_QR_N]={' + ','.join('0x%x' % int(''.join(map(str, r)), 2) for r in q) + '};\n')
