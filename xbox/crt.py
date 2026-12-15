# SPDX-License-Identifier: GPL-3.0-only
# Draws the monitor overlay: an off-white mid-2000s CRT bezel with a clear, scanlined screen.
# Original art, no brand. Writes data/crt_<mode>.raw (A8R8G8B8, linear) and, given a screenshot, a preview PNG.
#   python xbox/crt.py [game.ppm]
import math, os, struct, sys, zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# mode: (width, height, screen x, y, w, h) -- keep in step with LAYOUT in main.cpp
LAYOUT = {"720": (1280, 720, 128, 40, 1024, 592), "480": (640, 480, 40, 30, 560, 384)}

FONT = {"S": ["0111", "1000", "0110", "0001", "1110"], "W": ["10001", "10001", "10101", "10101", "01010"],
        "F": ["1111", "1000", "1110", "1000", "1000"], "X": ["10001", "01010", "00100", "01010", "10001"],
        "T": ["111", "010", "010", "010", "010"], "E": ["111", "100", "110", "100", "111"],
        "A": ["010", "101", "111", "101", "101"], "M": ["10001", "11011", "10101", "10001", "10001"],
        "R": ["110", "101", "110", "101", "101"], "U": ["101", "101", "101", "101", "111"],
        "G": ["0111", "1000", "1011", "1001", "0110"], "N": ["10001", "11001", "10101", "10011", "10001"]}


def lettering(word):
    """the lit cells of a word in FONT, and its width in cells"""
    cells, cx = set(), 0
    for ch in word:
        g = FONT["S" if ch == "S" else ch]
        cells.update((cx + i, j) for j, row in enumerate(g) for i, bit in enumerate(row) if bit == "1")
        cx += len(g[0]) + 1
    return cells, cx - 1


def rbox(px, py, x, y, w, h, r):
    """signed distance to a rounded rectangle, negative inside"""
    qx = abs(px - (x + w / 2.0)) - (w / 2.0 - r)
    qy = abs(py - (y + h / 2.0)) - (h / 2.0 - r)
    return math.hypot(max(qx, 0.0), max(qy, 0.0)) + min(max(qx, qy), 0.0) - r


def cover(d):
    return min(1.0, max(0.0, 0.5 - d))


def mix(a, b, t):
    return (a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t)


def over(dst, rgb, a):
    """composite rgb at alpha a over premultiplied (r, g, b, alpha)"""
    k = 1.0 - a
    return (rgb[0] * a + dst[0] * k, rgb[1] * a + dst[1] * k, rgb[2] * a + dst[2] * k, a + dst[3] * k)


CYAN, PINK = (40, 236, 255), (255, 46, 190)


def neon_sticker(p, u, v, w, h, cell, lines, s):
    """synthwave sticker: night sky, sunset, perspective grid, glowing tube lettering"""
    x0, y0 = -w / 2.0, -h / 2.0
    edge = rbox(u, v, x0, y0, w, h, 6 * s)
    p = over(p, (0, 0, 0), 0.22 * cover(rbox(u, v - 2 * s, x0, y0, w, h, 6 * s)))
    p = over(p, PINK, 0.30 * max(0.0, 1 - max(edge, 0.0) / (7 * s)) * (1 - cover(edge)))     # halo on the plastic
    if edge >= 1:
        return p
    t = (v - y0) / h
    p = over(p, mix((18, 8, 44), (62, 14, 86), t), cover(edge))
    horizon = y0 + h * 0.80
    sun = math.hypot(u, v - horizon) - h * 0.42
    if v < horizon and (v < horizon - h * 0.12 or int(v - y0) % 3):     # slatted setting sun
        p = over(p, mix((255, 196, 60), (255, 40, 150), (v - (horizon - h * 0.42)) / (h * 0.42)), 0.55 * cover(sun))
    if v >= horizon:
        d = v - horizon
        depth = max(d, 0.6) / (h * 0.20)
        rows = (depth * depth * 3.2) % 1.0
        cols = abs(((u / (w * 0.13)) / (0.35 + depth)) % 1.0 - 0.5)
        grid = max(1.0 if rows < 0.22 else 0.0, 1.0 if cols > 0.44 else 0.0, 1.0 if d < 1.2 else 0.0)
        p = over(p, (20, 6, 40), cover(edge))
        p = over(p, PINK, 0.55 * grid * cover(edge))
    for line, (cells, n) in enumerate(lines):
        gx = u / cell + n / 2.0
        gy = v / cell + 5.5 - line * 6
        if not (-2 < gx < n + 2 and -2 < gy < 7):
            continue
        near = 9.0
        for j in range(int(gy) - 2, int(gy) + 3):
            for i in range(int(gx) - 2, int(gx) + 3):
                if (i, j) in cells:
                    near = min(near, math.hypot(max(abs(gx - i - 0.5) - 0.5, 0.0), max(abs(gy - j - 0.5) - 0.5, 0.0)))
        colour = CYAN if line == 0 else PINK
        p = over(p, (10, 2, 24), 0.65 * cover((near - 0.55) * cell))            # dark keyline for contrast
        p = over(p, colour, 0.55 * max(0.0, 1 - near / 1.4) * cover(edge))      # glow
        if near == 0.0:
            p = over(p, mix(colour, (255, 255, 255), 0.55), 1.0)
    # neon tube round the rim: cyan at the top fading to pink
    p = over(p, mix(CYAN, PINK, t), cover(abs(edge + 2.0 * s) - 1.2 * s))
    return p


def render(mode):
    W, H, sx, sy, sw, sh = LAYOUT[mode]
    s = W / 1280.0 if mode == "720" else 0.56
    case = (round(34 * s), round(8 * s), W - 2 * round(34 * s), H - round(16 * s))
    chin_y = (sy + sh + case[1] + case[3]) / 2.0 + 4 * s
    led = (W - sx - 34 * s, chin_y)
    knobs = [(W - sx - 110 * s, chin_y), (W - sx - 160 * s, chin_y)]
    sticker = (sx + 36 * s, chin_y)
    cell = max(2, round(4 * s))
    text_x, text_y = W / 2.0 - 11 * cell, chin_y - 2.5 * cell
    text = set()
    cx = 0
    for ch in "SWFX":
        g = FONT[ch]
        for j, row in enumerate(g):
            for i, bit in enumerate(row):
                if bit == "1":
                    text.add((cx + i, j))
        cx += len(g[0]) + 1
    text_x = W / 2.0 - (cx - 1) * cell / 2.0

    # the Team Resurgent sticker, stuck on slightly crooked
    tr_at = (sx + 268 * s, chin_y + 1 * s)
    tr_cell = max(1, round(3.4 * s))
    tr_lines = [lettering("TEAM"), lettering("RESURGENT")]
    tr_w = max(n for _, n in tr_lines) * tr_cell + 8 * tr_cell
    tr_h = 20 * tr_cell
    tr_cos, tr_sin = math.cos(math.radians(-3)), math.sin(math.radians(-3))

    out = bytearray(W * H * 4)
    for y in range(H):
        py = y + 0.5
        for x in range(W):
            px = x + 0.5
            opening = rbox(px, py, sx, sy, sw, sh, 26 * s)
            p = (0.0, 0.0, 0.0, 0.0)
            if opening < -1.0:
                # inside the tube: scanlines, darkening towards the corners, a soft glare
                nx, ny = (px - sx) / sw * 2 - 1, (py - sy) / sh * 2 - 1
                vig = min(0.55, max(0.0, (nx * nx) ** 3 + (ny * ny) ** 3 - 0.02) * 0.45)
                inner = max(0.0, 1.0 + opening / (18 * s)) * 0.55
                scan = 0.20 if y % 3 == 2 else 0.0
                p = over(p, (0, 0, 0), 1 - (1 - vig) * (1 - scan) * (1 - inner))
                glare = max(0.0, 1.0 - math.hypot((nx + 0.55) / 0.75, (ny + 0.75) / 0.42))
                if glare > 0:
                    p = over(p, (255, 255, 255), 0.09 * glare)
            else:
                # the desk behind, then the case
                p = over(p, (38, 30, 34), 1.0)
                shadow = rbox(px, py, case[0], case[1] + 8 * s, case[2], case[3], 34 * s)
                p = over(p, (0, 0, 0), 0.5 * cover(shadow / (10 * s)))
                d = rbox(px, py, case[0], case[1], case[2], case[3], 34 * s)
                if d < 1:
                    t = (py - case[1]) / case[3]
                    plastic = mix((240, 234, 216), (214, 205, 182), t)
                    plastic = mix(plastic, (255, 252, 240), max(0.0, 1 + d / (7 * s)) * (1 - t) * 0.9)   # lit top edge
                    plastic = mix(plastic, (168, 157, 132), max(0.0, 1 + d / (9 * s)) * t * 0.8)          # shaded bottom
                    grain = ((x * 37 + y * 91 + (x * y) % 13) % 7) - 3
                    plastic = (plastic[0] + grain, plastic[1] + grain, plastic[2] + grain)
                    p = over(p, plastic, cover(d))
                    # recess around the tube: a step down, then the dark gasket
                    step = rbox(px, py, sx - 20 * s, sy - 18 * s, sw + 40 * s, sh + 36 * s, 40 * s)
                    if step < 1:
                        slope = mix((170, 161, 140), (228, 221, 201), (py - sy) / sh)
                        p = over(p, slope, cover(step))
                    gasket = rbox(px, py, sx - 6 * s, sy - 6 * s, sw + 12 * s, sh + 12 * s, 31 * s)
                    p = over(p, (34, 32, 33), cover(gasket))
                    # power light with a glow
                    dl = math.hypot(px - led[0], py - led[1])
                    if dl < 20 * s:
                        p = over(p, (120, 255, 120), 0.35 * max(0.0, 1 - dl / (20 * s)))
                        p = over(p, (70, 70, 60), cover(dl - 8 * s))
                        p = over(p, (110, 240, 110), cover(dl - 5.5 * s))
                        p = over(p, (230, 255, 220), cover(math.hypot(px - led[0] + 2 * s, py - led[1] + 2 * s) - 1.6 * s))
                    for kx, ky in knobs:
                        dk = math.hypot(px - kx, py - ky)
                        if dk < 20 * s:
                            p = over(p, (0, 0, 0), 0.3 * cover(math.hypot(px - kx, py - ky - 3 * s) - 15 * s))
                            p = over(p, mix((246, 241, 227), (176, 166, 143), (py - ky + 14 * s) / (28 * s)), cover(dk - 14 * s))
                            p = over(p, (120, 112, 96), cover(rbox(px, py, kx - 1.5 * s, ky - 12 * s, 3 * s, 9 * s, 1.5 * s)))
                    # speaker slits
                    for i in range(7):
                        gx = sx + 78 * s + i * 12 * s
                        p = over(p, (132, 123, 104), cover(rbox(px, py, gx, chin_y - 13 * s, 5 * s, 26 * s, 2.5 * s)))
                    # a little smiley sticker
                    ds = math.hypot(px - sticker[0], py - sticker[1])
                    if ds < 22 * s:
                        p = over(p, (255, 255, 255), cover(ds - 20 * s))
                        p = over(p, (255, 208, 70), cover(ds - 17 * s))
                        for ex in (-6, 6):
                            p = over(p, (70, 45, 30), cover(math.hypot(px - sticker[0] - ex * s, py - sticker[1] + 4 * s) - 2.4 * s))
                        mouth = abs(math.hypot(px - sticker[0], py - sticker[1] + 1 * s) - 9 * s) - 1.6 * s
                        if py > sticker[1] + 2 * s:
                            p = over(p, (70, 45, 30), cover(mouth))
                    dx, dy = px - tr_at[0], py - tr_at[1]
                    if abs(dx) < tr_w and abs(dy) < tr_h:
                        u, v = dx * tr_cos + dy * tr_sin, dy * tr_cos - dx * tr_sin
                        p = neon_sticker(p, u, v, tr_w, tr_h, tr_cell, tr_lines, s)
                    i, j = int((px - text_x) // cell), int((py - text_y) // cell)
                    if (i, j) in text:
                        p = over(p, (138, 128, 108), 1.0)
                    # anti-aliased lip of the tube
                    p = (p[0] * cover(-opening), p[1] * cover(-opening), p[2] * cover(-opening), p[3] * cover(-opening))
            a = p[3]
            o = (y * W + x) * 4
            if a > 0:
                out[o] = min(255, max(0, int(p[2] / a)))
                out[o + 1] = min(255, max(0, int(p[1] / a)))
                out[o + 2] = min(255, max(0, int(p[0] / a)))
                out[o + 3] = min(255, int(a * 255 + 0.5))
    return out


def preview(overlay, mode, ppm, path):
    W, H, sx, sy, sw, sh = LAYOUT[mode]
    _, dim, _, px = open(ppm, "rb").read().split(b"\n", 3)
    gw, gh = map(int, dim.split())
    th = sw * gh // gw
    ty = sy + (sh - th) // 2
    raw = bytearray()
    for y in range(H):
        raw.append(0)
        for x in range(W):
            base = (0, 0, 0)
            if sx <= x < sx + sw and ty <= y < ty + th:
                i = ((y - ty) * gh // th * gw + (x - sx) * gw // sw) * 3
                base = px[i:i + 3]
            o = (y * W + x) * 4
            a = overlay[o + 3] / 255.0
            raw += bytes((int(overlay[o + 2] * a + base[0] * (1 - a)), int(overlay[o + 1] * a + base[1] * (1 - a)),
                          int(overlay[o] * a + base[2] * (1 - a))))
    chunk = lambda t, b: struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b))
    open(path, "wb").write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 2, 0, 0, 0))
                           + chunk(b"IDAT", zlib.compress(bytes(raw))) + chunk(b"IEND", b""))


os.makedirs(os.path.join(ROOT, "data"), exist_ok=True)
for mode in LAYOUT:
    art = render(mode)
    open(os.path.join(ROOT, "data", "crt_%s.raw" % mode), "wb").write(art)
    if len(sys.argv) > 1:
        preview(art, mode, sys.argv[1], os.path.join(ROOT, "test", "crt_%s.png" % mode))
print("overlay written")
