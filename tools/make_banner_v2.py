# Riptide banner art v2: draws data\riptide-logo.png as a Vice City coastal sunset scene with the Riptide wordmark on
# top, all in code (no outside art or fonts beyond Windows' own Segoe). The menu draws riptide-logo.png centred in the
# banner at 74% of its height, as wide as the PNG's aspect asks (up to 80% of the menu), over its own navy banner
# gradient. So the scene is 5:1 and feathers out to transparent at its edges: it melts into the banner instead of
# sitting in it as a box, and the wordmark keeps the size and place the old 807x270 logo had at the default width.
#
# Run: python make_banner_v2.py [a|b|c|all]   (Pillow + numpy). Writes riptide-logo-<v>.png, previews, and
# riptide-logo.png from the chosen variant (FINAL below).
import math
import os
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
FONTS = r'C:\Windows\Fonts'
W, H = 1350, 270          # output: 5:1. At 1080p and the default menu width this is drawn 350x70 px.
SS = 2                    # supersampling
FINAL = 'a'


# ---------------------------------------------------------------- helpers
def smoothstep(e0, e1, x):
    t = np.clip((x - e0) / (e1 - e0), 0.0, 1.0)
    return t * t * (3 - 2 * t)


def stops(t, st):
    t = np.asarray(t, np.float32)
    out = np.zeros(t.shape + (3,), np.float32)
    ps = [s[0] for s in st]
    for k in range(3):
        out[..., k] = np.interp(t, ps, [s[1][k] / 255.0 for s in st])
    return out


def rgb(c):
    return np.array(c[:3], np.float32) / 255.0


def _box(a, r, axis):
    if r < 1:
        return a
    a = np.moveaxis(a, axis, -1)
    p = np.pad(a, [(0, 0)] * (a.ndim - 1) + [(r + 1, r)], mode='edge')
    c = np.cumsum(p, axis=-1, dtype=np.float64)
    out = (c[..., 2 * r + 1:] - c[..., :-2 * r - 1]) / (2 * r + 1)
    return np.moveaxis(out.astype(np.float32), -1, axis)


def blur(a, sigma):
    """Gaussian blur of a float array (h, w) or (h, w, c): three box passes."""
    if sigma <= 0.3:
        return a
    r = max(1, int(round((math.sqrt(12 * sigma * sigma / 3 + 1) - 1) / 2)))
    for _ in range(3):
        a = _box(_box(a, r, 0), r, 1)
    return a


def mask_from(img):
    return np.asarray(img, np.float32) / 255.0


def value_noise(h, w, cell_y, cell_x, rng):
    """Smooth noise 0..1: random values on a coarse grid, bicubic up."""
    gh, gw = max(2, int(h / cell_y) + 3), max(2, int(w / cell_x) + 3)
    g = (rng.random((gh, gw)) * 255).astype(np.uint8)
    im = Image.fromarray(g, 'L').resize((int(gw * cell_x), int(gh * cell_y)), Image.BICUBIC)
    return np.asarray(im, np.float32)[:h, :w] / 255.0


def over(dst, col, a):
    a = a[..., None] if a.ndim == 2 else a
    return dst * (1 - a) + col * a


def add(dst, col, a):
    a = a[..., None] if a.ndim == 2 else a
    return dst + col * a


def screen(dst, col, a):
    a = a[..., None] if a.ndim == 2 else a
    return 1 - (1 - dst) * (1 - np.clip(col * a, 0, 1))


# ---------------------------------------------------------------- scene parts
def draw_palm(d, x, y, hgt, lean, rng, s=1.0):
    """Palm silhouette into an L ImageDraw: a curved, ringed, tapering trunk with a flared foot, a crown with coconuts,
    and arching fronds whose leaflets are separate tapered blades (so light shows between them)."""
    p0 = (x, y)
    p2 = (x + lean * hgt, y - hgt)
    p1 = (x - lean * hgt * 0.25, y - hgt * 0.5)
    n = 160
    for i in range(n + 1):
        t = i / n
        bx = (1 - t) ** 2 * p0[0] + 2 * (1 - t) * t * p1[0] + t * t * p2[0]
        by = (1 - t) ** 2 * p0[1] + 2 * (1 - t) * t * p1[1] + t * t * p2[1]
        r = hgt * (0.020 * (1 - t) + 0.011 * t)
        r *= 1.0 + 0.9 * max(0.0, 0.06 - t) / 0.06 * 0.6      # flared foot
        r *= 0.93 if (i // 4) % 2 else 1.06                    # rings
        d.ellipse((bx - r, by - r, bx + r, by + r), fill=255)
    tx, ty = p2
    cr = hgt * 0.03
    d.ellipse((tx - cr, ty - cr * 0.7, tx + cr, ty + cr * 0.9), fill=255)
    for (ox, oy) in ((-0.6, 0.9), (0.5, 1.0), (0.0, 1.3)):  # coconuts
        cx, cy, rr = tx + ox * cr, ty + oy * cr, cr * 0.42
        d.ellipse((cx - rr, cy - rr, cx + rr, cy + rr), fill=255)
    # fronds: spread around the crown, the upper ones arching over, the lower ones hanging
    base = [-90, -55, -125, -20, -160, 10, -190, 40, -220, -95]
    for j, deg in enumerate(base):
        a = math.radians(deg + rng.uniform(-8, 8)) + lean * 0.6
        L = hgt * rng.uniform(0.40, 0.50) * (0.8 if j in (0, 9) else 1.0)
        horiz = abs(math.cos(a))
        bend = (0.30 + 0.55 * horiz) * L        # how far it sags by the tip
        m = 48
        spine = []
        for i in range(m + 1):
            t = i / m
            spine.append((tx + math.cos(a) * L * t, ty + math.sin(a) * L * t + bend * t ** 2.2))
        for i in range(m):  # rachis, thinning to the tip
            wd = max(1, int(round(hgt * 0.010 * (1 - i / m) + 1)))
            d.line((spine[i], spine[i + 1]), fill=255, width=wd)
        side_down = 1 if math.cos(a) >= 0 else -1  # which side of the rachis hangs lower
        nleaf = 26
        for i in range(3, nleaf):
            t = i / nleaf
            k = min(m - 1, int(t * m))
            (ax, ay), (bx, by) = spine[k], spine[k + 1]
            dx, dy = bx - ax, by - ay
            ln = math.hypot(dx, dy) or 1
            dx, dy = dx / ln, dy / ln
            env = L * 0.21 * math.sin(math.pi * min(1.0, 0.08 + t * 0.96)) ** 0.75
            for side in (-1, 1):
                if rng.random() < 0.10:
                    continue  # a gap, like a torn leaflet
                nx, ny = -dy * side, dx * side
                # blades sweep toward the tip and hang down, the lower side more
                hang = 0.15 + 0.35 * t + (0.25 if side == side_down else 0.0)
                vx = nx * 0.75 + dx * 0.55
                vy = ny * 0.75 + dy * 0.55 + hang
                vl = math.hypot(vx, vy) or 1
                vx, vy = vx / vl, vy / vl
                ln2 = env * rng.uniform(0.85, 1.1)
                wb = max(1.2, hgt * 0.0075 * (1.1 - t))  # blade width at its base
                mx, my = bx + vx * ln2 * 0.5, by + vy * ln2 * 0.5 + ln2 * 0.08
                ex, ey = bx + vx * ln2, by + vy * ln2 + ln2 * 0.12
                px_, py_ = -vy, vx
                d.polygon([(bx + px_ * wb, by + py_ * wb), (mx + px_ * wb * 0.6, my + py_ * wb * 0.6), (ex, ey),
                           (mx - px_ * wb * 0.6, my - py_ * wb * 0.6), (bx - px_ * wb, by - py_ * wb)], fill=255)


def draw_skyline(d, x0, x1, base, hgt, rng, windows):
    """Distant towers on the horizon; windows: list of (x, y, w, h) lit windows (filled in)."""
    x = x0
    while x < x1:
        bw = hgt * rng.uniform(0.10, 0.28)
        tall = rng.random() < 0.18
        bh = hgt * (rng.uniform(0.55, 1.0) if tall else rng.uniform(0.15, 0.5))
        d.rectangle((x, base - bh, x + bw, base), fill=255)
        if tall and rng.random() < 0.6:  # spire
            sx = x + bw * 0.5
            d.rectangle((sx - bw * 0.06, base - bh - hgt * 0.25, sx + bw * 0.06, base - bh), fill=255)
        if tall and rng.random() < 0.5:  # stepped top
            d.rectangle((x + bw * 0.15, base - bh - hgt * 0.08, x + bw * 0.85, base - bh), fill=255)
        # windows
        wy = base - bh + hgt * 0.06
        while wy < base - hgt * 0.04:
            wx = x + bw * 0.15
            while wx < x + bw * 0.85:
                if rng.random() < 0.22:
                    windows.append((wx, wy, max(1.5, bw * 0.08), max(1.5, hgt * 0.025)))
                wx += bw * 0.18
            wy += hgt * 0.07
        x += bw + hgt * rng.uniform(0.0, 0.06)


def scene(w, h, P, seed):
    rng = np.random.default_rng(seed)
    X = np.arange(w, dtype=np.float32)[None, :]
    Y = np.arange(h, dtype=np.float32)[:, None]
    hy = h * P['horizon']
    sx, sr = w * P['sun_x'], h * P['sun_r']
    sy = hy - sr * P['sun_rise']

    # sky
    tsky = np.clip(Y / hy, 0, 1) * np.ones_like(X)
    img = stops(tsky, P['sky'])
    # warm haze hugging the horizon around the sun
    haze = np.exp(-((X - sx) / (w * P['haze_w'])) ** 2) * np.exp(-((Y - hy) / (h * 0.22)) ** 2)
    img = screen(img, rgb(P['haze']), haze * P['haze_a'])

    # stars in the upper sky
    st = np.zeros((h, w), np.float32)
    n_st = int(w * h / (900 * SS * SS))
    ys = (rng.random(n_st) ** 1.6) * hy * 0.55
    xs = rng.random(n_st) * w
    st[ys.astype(int), xs.astype(int)] = rng.uniform(0.3, 1.0, n_st)
    st = np.clip(blur(st, 0.7 * SS) * 6, 0, 1)
    img = add(img, rgb((255, 240, 255)), st * 0.55 * (1 - smoothstep(0.2 * hy, 0.6 * hy, Y)))

    # light rays from the sun
    ang = np.arctan2(Y - sy, X - sx)
    rad = np.hypot(X - sx, Y - sy)
    ray = np.zeros_like(ang)
    for f, a in [(7, 1.0), (13, 0.7), (23, 0.5), (37, 0.35)]:
        ray += a * np.sin(ang * f + rng.uniform(0, 6.28))
    ray = np.clip((ray / 2.55 + 1) / 2, 0, 1) ** 5
    ray *= np.exp(-rad / (h * 1.4)) * smoothstep(sr * 0.9, sr * 1.6, rad) * (Y < hy)
    img = screen(img, rgb(P['ray']), ray * P['ray_a'])

    # streak clouds lit from below
    cl = Image.new('L', (w, h), 0)
    cd = ImageDraw.Draw(cl)
    for (cx, cy, cw, ch) in P['clouds']:
        for _ in range(6):
            ox, oy = rng.uniform(-0.3, 0.3) * cw * w, rng.uniform(-0.6, 0.6) * ch * h
            rw, rh = cw * w * rng.uniform(0.35, 0.7), ch * h * rng.uniform(0.35, 0.8)
            cd.ellipse((cx * w + ox - rw, cy * h + oy - rh, cx * w + ox + rw, cy * h + oy + rh), fill=255)
    clm = blur(mask_from(cl), 2.2 * SS)
    cn = value_noise(h, w, 6 * SS, 60 * SS, rng)
    clm = clm * (0.55 + 0.45 * cn)
    img = over(img, rgb(P['cloud_dark']), clm * 0.75)
    # lit underside: the bottom edge of each cloud, shifted
    under = np.clip(clm - np.roll(clm, -int(0.012 * h), axis=0), 0, 1)
    img = screen(img, rgb(P['cloud_lit']), np.clip(under * 3.0, 0, 1) * 0.9)

    # the sun: disc, retro slats on its lower half, glow
    sm = Image.new('L', (w, h), 0)
    ImageDraw.Draw(sm).ellipse((sx - sr, sy - sr, sx + sr, sy + sr), fill=255)
    sun = mask_from(sm)
    if P['slats']:
        rel = (Y - (sy - sr * 0.05)) / sr  # 0 at the middle, 1 at the bottom
        k = 7
        band = (rel * k) % 1.0
        gap = np.clip(rel, 0, 1) * 0.55
        slat = np.where(rel > 0, (band > gap).astype(np.float32), 1.0)
        sun = sun * slat
    sun = sun * (Y < hy)
    scol = stops(np.clip((Y - (sy - sr)) / (2 * sr), 0, 1) * np.ones_like(X), P['sun'])
    glow1 = blur(sun, 0.05 * h)
    glow2 = blur(mask_from(sm) * (Y < hy), 0.22 * h)
    img = screen(img, rgb(P['sun_glow']), np.clip(glow2 * 1.3, 0, 1) * 0.75)
    img = screen(img, rgb(P['sun_glow2']), np.clip(glow1 * 1.2, 0, 1) * 0.6)
    img = over(img, scol, sun)
    # clouds crossing in front of the sun keep a thin dark line
    img = over(img, rgb(P['cloud_dark']), clm * 0.45 * blur(mask_from(sm), 3 * SS))

    # skyline silhouette on the horizon
    sk = Image.new('L', (w, h), 0)
    sd = ImageDraw.Draw(sk)
    wins = []
    for (a0, a1, hh) in P['skyline']:
        draw_skyline(sd, a0 * w, a1 * w, hy + 1, hh * h, rng, wins)
    skm = mask_from(sk)
    img = over(img, rgb(P['city']), skm * P['city_a'])
    wl = Image.new('L', (w, h), 0)
    wd = ImageDraw.Draw(wl)
    for (wx, wy, ww, wh) in wins:
        wd.rectangle((wx, wy, wx + ww, wy + wh), fill=int(rng.uniform(120, 255)))
    wlm = mask_from(wl) * skm
    img = add(img, rgb(P['window']), wlm * 0.8)
    img = screen(img, rgb(P['window']), blur(wlm, 2 * SS) * 0.6)

    # sea
    tsea = np.clip((Y - hy) / (h - hy), 0, 1) * np.ones_like(X)
    sea = stops(tsea, P['sea'])
    img = np.where((Y >= hy)[..., None], sea, img)
    # mirror the sky glow on the water
    img = screen(img, rgb(P['haze']), haze * (Y >= hy) * 0.55)

    # waves: back to front, each a little taller, longer and brighter at the crest
    n = P['waves']
    for i in range(n):
        f = (i + 1) / n
        base = hy + (h - hy) * (0.10 + 0.95 * f ** 1.5)
        A = h * (0.006 + 0.075 * f ** 2.2)
        lam = h * (0.18 + 2.2 * f ** 1.7)
        k = 2 * math.pi / lam
        ph = rng.uniform(0, 6.28, 3)
        s = np.sin(k * X[0] + ph[0]) + 0.45 * np.sin(2.13 * k * X[0] + ph[1]) + 0.18 * np.sin(4.7 * k * X[0] + ph[2])
        s = (s - s.min()) / (s.max() - s.min())
        crest = base - A * 2.2 * s ** 2.4
        cover = np.clip(Y - crest[None, :] + 0.5, 0, 1)
        depth = np.clip((Y - crest[None, :]) / (A * 2.5 + h * 0.035), 0, 1)
        col = stops(depth ** 0.7, [(0, P['wave_lit']),
                                   (1, P['wave_deep'])])
        # sunset light on the faces near the sun
        sunlit = np.exp(-((X - sx) / (w * (0.10 + 0.25 * f))) ** 2)
        col = screen(col, rgb(P['glint']), (sunlit * (1 - depth) * 0.35))
        img = over(img, col, cover * (0.55 + 0.45 * f))
        # foam on the crests, broken up by noise
        nz = value_noise(h, w, 4 * SS, (14 + 40 * f) * SS, rng)
        dist = Y - crest[None, :]
        th = (0.8 + 3.2 * f) * SS
        band = np.exp(-(dist / th) ** 2) * (dist > -th * 0.6)
        foamy = smoothstep(0.35, 0.9, s)[None, :] * smoothstep(0.35, 0.75, nz)
        img = screen(img, rgb(P['foam']), np.clip(band * foamy * (0.5 + 0.6 * f), 0, 1))
        # lace: streaks of foam trailing down the face
        if f > 0.3:
            lace = smoothstep(0.66, 0.82, value_noise(h, w, 2.5 * SS, 22 * SS * (0.5 + f), rng))
            lz = np.exp(-np.clip(dist, 0, None) / (A * 1.2 + 1)) * (dist > 0)
            img = screen(img, rgb(P['foam']), lace * lz * smoothstep(0.3, 0.9, s)[None, :] * 0.22 * f)
        # spray above the tallest crests in front
        if P.get('spray') and f > 0.6:
            sp = np.zeros((h, w), np.float32)
            cnt = int(w * f * 0.25)
            xs = rng.random(cnt * 4) * w
            keep = s[np.clip(xs.astype(int), 0, w - 1)] > 0.75
            xs = xs[keep][:cnt]
            ys = crest[np.clip(xs.astype(int), 0, w - 1)] - np.abs(rng.normal(0, A * 1.1 + 2, xs.size))
            ok = (ys >= 0) & (ys < h)
            sp[ys[ok].astype(int), xs[ok].astype(int)] = rng.uniform(0.4, 1.0, ok.sum())
            spm = np.clip(blur(sp, 0.8 * SS) * 7, 0, 1)
            img = screen(img, rgb(P['foam']), spm * 0.8)
            img = screen(img, rgb(P['foam']), blur(spm, 4 * SS) * 0.5)

    # sun glitter on the water: short horizontal dashes in a column under the sun, wider nearer
    d = np.clip((Y - hy) / (h - hy), 0, 1)
    gl_w = w * (0.025 + 0.12 * d)
    col_m = np.exp(-((X - sx) / gl_w) ** 2) * (Y > hy + 1)
    dash = value_noise(h, w, 1.3 * SS, 16 * SS, rng)
    dash = smoothstep(0.58 - 0.12 * d, 0.80, dash)
    img = screen(img, rgb(P['glint']), np.clip(dash * col_m * 1.2, 0, 1))
    img = screen(img, rgb(P['glint']), blur(dash * col_m, 3 * SS) * 0.6)
    # a hot line on the horizon
    hl = np.exp(-((Y - hy) / (0.9 * SS)) ** 2) * np.exp(-((X - sx) / (w * 0.22)) ** 2)
    img = screen(img, rgb(P['glint']), hl * 0.9)

    # palms in front
    pm = Image.new('L', (w, h), 0)
    pd = ImageDraw.Draw(pm)
    for (px, py, ph_, lean) in P['palms']:
        draw_palm(pd, px * w, py * h, ph_ * h, lean, rng, SS)
        mr = ph_ * h  # the beach it stands on: a low dark mound, feathered away by the banner's edge
        pd.ellipse((px * w - mr * 0.45, py * h - mr * 0.12, px * w + mr * 0.45, py * h + mr * 0.12), fill=255)
    pmm = mask_from(pm)
    rim = np.clip(pmm - np.roll(np.roll(pmm, int(1.2 * SS), axis=1 if P['sun_x'] > 0.5 else 1), 0, axis=0), 0, 1)
    img = over(img, rgb(P['palm']), pmm)
    img = screen(img, rgb(P['palm_rim']), rim * 0.35)

    # vignette
    v = ((X / w - 0.5) / 0.55) ** 2 + ((Y / h - 0.45) / 0.9) ** 2
    img = img * (1 - 0.35 * np.clip(v, 0, 1))[..., None]
    return np.clip(img, 0, 1)


# ---------------------------------------------------------------- wordmarks
def skew(im, k):
    w, h = im.size
    extra = int(abs(k) * h) + 2
    return im.transform((w + extra, h), Image.AFFINE, (1, k, -k * h, 0, 1, 0), Image.BICUBIC)


def word_mask(text, font_file, size, k, w, h, cx, cy, box_w, box_h, spacing=0, stroke=0):
    font = ImageFont.truetype(os.path.join(FONTS, font_file), size)
    if spacing:
        widths = [font.getbbox(c)[2] - font.getbbox(c)[0] for c in text]
        tw = sum(font.getlength(c) for c in text) + spacing * (len(text) - 1)
        box = font.getbbox(text)
        th = box[3] - box[1]
        pad = size // 3
        m = Image.new('L', (int(tw) + pad * 2, th + pad * 2), 0)
        d = ImageDraw.Draw(m)
        x = pad
        for c in text:
            d.text((x, pad - box[1]), c, font=font, fill=255, stroke_width=stroke, stroke_fill=255)
            x += font.getlength(c) + spacing
    else:
        box = font.getbbox(text)
        pad = size // 3
        m = Image.new('L', (box[2] - box[0] + pad * 2, box[3] - box[1] + pad * 2), 0)
        ImageDraw.Draw(m).text((pad - box[0], pad - box[1]), text, font=font, fill=255, stroke_width=stroke, stroke_fill=255)
    m = skew(m, k)
    bb = m.getbbox()
    m = m.crop(bb)
    sc = min(box_w / m.size[0], box_h / m.size[1])
    m = m.resize((max(1, int(m.size[0] * sc)), max(1, int(m.size[1] * sc))), Image.LANCZOS)
    full = Image.new('L', (w, h), 0)
    ox, oy = int(cx - m.size[0] / 2), int(cy - m.size[1] / 2)
    full.paste(m, (ox, oy))
    return full, (ox, oy, m.size[0], m.size[1])


def swash(w, h, x0, x1, y, depth, thick, curl=True):
    """A tapered brush stroke that dips and lifts, ending in a small wave curl."""
    m = Image.new('L', (w, h), 0)
    d = ImageDraw.Draw(m)
    n = 400
    last = None
    for i in range(n):
        t = i / (n - 1)
        x = x0 + (x1 - x0) * t
        yy = y + math.sin(t * math.pi) * depth * 0.55 - (t ** 3) * depth * 1.1
        r = thick * (0.2 + 0.8 * math.sin(min(1.0, t * 1.1) * math.pi) ** 0.6)
        d.ellipse((x - r, yy - r, x + r, yy + r), fill=255)
        last = (x, yy)
    if curl:
        lx, ly = last
        R = depth * 0.75
        cx, cy = lx - R * 0.1, ly + R
        for i in range(160):
            t = i / 159
            a = -math.pi / 2 + t * math.pi * 1.5
            rr = R * (1 - 0.45 * t)
            x, yy = cx + math.cos(a) * rr, cy + math.sin(a) * rr
            r = thick * 0.55 * (1 - t) + 1
            d.ellipse((x - r, yy - r, x + r, yy + r), fill=255)
    return m


def layer(mask, col):
    return mask, rgb(col)


def neon_word(w, h, P):
    """The Riptide script as a neon tube (the brand's look), on a dark backing so it reads on the bright sky."""
    full, (ox, oy, mw, mh) = word_mask('Riptide', 'segoescb.ttf', 190 * SS, 0.12, w, h, w * 0.5, h * 0.43,
                                       w * P['word_w'], h * P['word_h'])
    full = full.filter(ImageFilter.MaxFilter(3 if SS == 1 else 5))
    sw = swash(w, h, ox + mw * 0.08, ox + mw * 0.96, oy + mh + h * 0.035, h * 0.075, 3.2 * SS, curl=False)
    m = mask_from(full)
    s = mask_from(sw)
    core = mask_from(full.filter(ImageFilter.MinFilter(7 if SS == 1 else 13)))
    score = mask_from(sw.filter(ImageFilter.MinFilter(5)))
    both = np.maximum(m, s)
    layers = []  # (alpha, colour, mode)
    backing = np.clip(blur(both, 7 * SS) * 2.2, 0, 1)
    layers.append((backing * P['backing_a'], rgb(P['backing']), 'over'))
    for col, r, g in P['glows']:
        layers.append((np.clip(blur(both, r * SS) * g, 0, 1), rgb(col), 'over'))
    layers.append((m, rgb(P['rim']), 'over'))
    layers.append((core, rgb(P['core']), 'over'))
    layers.append((np.clip(blur(core, 1.2 * SS) * 0.8, 0, 1), rgb((255, 255, 255)), 'over'))
    layers.append((s, rgb(P['swash_rim']), 'over'))
    layers.append((score, rgb(P['swash_core']), 'over'))
    return layers


def block_word(w, h, P):
    """RIPTIDE in a heavy italic: aqua-to-white fill, dark outline, aqua glow, coral swash."""
    full, (ox, oy, mw, mh) = word_mask('RIPTIDE', 'seguibli.ttf', 200 * SS, 0.04, w, h, w * 0.5, h * 0.44,
                                       w * P['word_w'], h * P['word_h'], spacing=6 * SS)
    m = mask_from(full)
    Y = np.arange(h, dtype=np.float32)[:, None] * np.ones((1, w), np.float32)
    t = np.clip((Y - oy) / mh, 0, 1)
    fill = stops(t, P['fill'])
    outline = np.clip(blur(m, 1.6 * SS) * 4, 0, 1)
    sw = mask_from(swash(w, h, ox + mw * 0.02, ox + mw * 0.98, oy + mh + h * 0.05, h * 0.06, 3.0 * SS, curl=False))
    layers = []
    layers.append((np.clip(blur(np.maximum(m, sw), 8 * SS) * 2.0, 0, 1) * P['backing_a'], rgb(P['backing']), 'over'))
    for col, r, g in P['glows']:
        layers.append((np.clip(blur(np.maximum(m, sw), r * SS) * g, 0, 1), rgb(col), 'over'))
    layers.append((outline, rgb(P['outline']), 'over'))
    layers.append((m, fill, 'over'))
    # a gloss line across the top third of the letters
    gloss = m * smoothstep(0.30, 0.36, t) * (1 - smoothstep(0.36, 0.40, t))
    layers.append((gloss * 0.35, rgb((255, 255, 255)), 'over'))
    layers.append((sw, rgb(P['swash_rim']), 'over'))
    layers.append((mask_from(Image.fromarray((sw * 255).astype(np.uint8)).filter(ImageFilter.MinFilter(5))),
                   rgb(P['swash_core']), 'over'))
    return layers


# ---------------------------------------------------------------- variants
VARIANTS = {
    # A: Vice sunset. Slatted retro sun, magenta-to-gold sky, skyline, palms, sea in sunset light, neon script.
    'a': dict(
        name='Vice Sunset (neon script)',
        horizon=0.66, sun_x=0.5, sun_r=0.30, sun_rise=0.55, slats=True,
        sky=[(0, (10, 22, 58)), (0.28, (44, 22, 92)), (0.55, (150, 36, 118)), (0.80, (255, 92, 96)),
             (0.94, (255, 160, 92)), (1.0, (255, 205, 130))],
        haze=(255, 120, 90), haze_w=0.30, haze_a=0.55,
        ray=(255, 170, 120), ray_a=0.22,
        clouds=[(0.30, 0.30, 0.10, 0.018), (0.68, 0.22, 0.12, 0.016), (0.56, 0.42, 0.09, 0.012),
                (0.20, 0.47, 0.07, 0.010), (0.83, 0.40, 0.08, 0.012)],
        cloud_dark=(70, 26, 86), cloud_lit=(255, 130, 120),
        sun=[(0, (255, 238, 150)), (0.5, (255, 150, 90)), (1.0, (255, 60, 130))],
        sun_glow=(255, 70, 120), sun_glow2=(255, 190, 120),
        skyline=[(0.57, 0.84, 0.19), (0.17, 0.41, 0.14)], city=(44, 18, 66), city_a=0.97, window=(255, 190, 120),
        sea=[(0, (120, 40, 110)), (0.25, (50, 24, 84)), (1.0, (6, 24, 46))],
        waves=7, wave_lit=(40, 120, 140), wave_deep=(6, 26, 50), foam=(220, 255, 250),
        glint=(255, 190, 120),
        palms=[(0.075, 1.02, 0.84, 0.10), (0.125, 1.02, 0.64, -0.08), (0.92, 1.02, 0.82, -0.12),
               (0.875, 1.02, 0.60, 0.06)],
        palm=(14, 6, 24), palm_rim=(255, 120, 110),
        word='neon', word_w=0.60, word_h=0.80,
        backing=(10, 4, 26), backing_a=0.70,
        glows=[((120, 40, 255), 18, 1.0), ((220, 40, 200), 9, 1.4), ((255, 60, 170), 4, 1.8)],
        rim=(255, 70, 175), core=(255, 225, 244), swash_rim=(34, 230, 210), swash_core=(210, 255, 250),
        feather=(0.11, 0.16, 0.12),
    ),
    # B: Riptide swell. Dusk teal sea, big foaming swell, low gold sun, heavy italic RIPTIDE in the menu's aqua/coral.
    'b': dict(
        name='Dusk Swell (block italic)',
        horizon=0.58, sun_x=0.70, sun_r=0.17, sun_rise=0.35, slats=False,
        sky=[(0, (8, 26, 60)), (0.40, (22, 52, 98)), (0.72, (120, 80, 130)), (0.90, (255, 140, 100)),
             (1.0, (255, 210, 150))],
        haze=(255, 150, 100), haze_w=0.25, haze_a=0.5,
        ray=(255, 200, 150), ray_a=0.18,
        clouds=[(0.25, 0.25, 0.14, 0.02), (0.62, 0.32, 0.10, 0.014), (0.85, 0.20, 0.10, 0.016),
                (0.45, 0.45, 0.08, 0.010)],
        cloud_dark=(40, 44, 92), cloud_lit=(255, 160, 120),
        sun=[(0, (255, 248, 210)), (1.0, (255, 190, 120))],
        sun_glow=(255, 120, 80), sun_glow2=(255, 220, 170),
        skyline=[(0.08, 0.30, 0.08)], city=(16, 30, 60), city_a=0.85, window=(140, 255, 240),
        sea=[(0, (70, 90, 130)), (0.3, (14, 70, 100)), (1.0, (3, 22, 40))],
        waves=8, wave_lit=(34, 200, 190), wave_deep=(4, 34, 58), foam=(235, 255, 252),
        glint=(255, 210, 150),
        palms=[(0.93, 1.02, 0.98, -0.12), (0.885, 1.02, 0.70, 0.05)],
        palm=(4, 14, 26), palm_rim=(255, 170, 120),
        word='block', word_w=0.58, word_h=0.62,
        fill=[(0, (255, 255, 255)), (0.55, (200, 255, 248)), (1.0, (34, 230, 210))],
        outline=(4, 16, 32), backing=(2, 10, 24), backing_a=0.65,
        glows=[((34, 230, 210), 16, 0.9), ((34, 230, 210), 6, 1.1)],
        swash_rim=(255, 122, 89), swash_core=(255, 220, 190),
        feather=(0.11, 0.16, 0.12),
    ),
    # C: Neon night. Moonlit sea, the city lit up in pink and aqua, script word in the menu's aqua with coral.
    'c': dict(
        name='Neon Night (aqua script)',
        horizon=0.64, sun_x=0.5, sun_r=0.22, sun_rise=0.25, slats=True,
        sky=[(0, (6, 14, 38)), (0.45, (20, 22, 72)), (0.80, (90, 30, 110)), (1.0, (220, 60, 140))],
        haze=(255, 60, 160), haze_w=0.45, haze_a=0.45,
        ray=(255, 120, 200), ray_a=0.10,
        clouds=[(0.30, 0.30, 0.12, 0.014), (0.72, 0.26, 0.12, 0.012)],
        cloud_dark=(30, 20, 60), cloud_lit=(255, 90, 180),
        sun=[(0, (255, 200, 120)), (0.6, (255, 80, 160)), (1.0, (180, 40, 200))],
        sun_glow=(255, 40, 160), sun_glow2=(255, 120, 200),
        skyline=[(0.18, 0.46, 0.16), (0.54, 0.84, 0.18)], city=(10, 8, 30), city_a=1.0, window=(60, 255, 230),
        sea=[(0, (90, 30, 120)), (0.3, (24, 16, 64)), (1.0, (4, 10, 30))],
        waves=7, wave_lit=(30, 150, 170), wave_deep=(4, 14, 40), foam=(200, 255, 248),
        glint=(255, 110, 200),
        palms=[(0.08, 1.02, 0.95, 0.10), (0.92, 1.02, 0.90, -0.10)],
        palm=(4, 4, 16), palm_rim=(60, 255, 230),
        word='neon', word_w=0.60, word_h=0.80,
        backing=(4, 6, 22), backing_a=0.72,
        glows=[((20, 120, 255), 18, 1.0), ((34, 230, 210), 9, 1.4), ((34, 230, 210), 4, 1.8)],
        rim=(34, 230, 210), core=(225, 255, 252), swash_rim=(255, 122, 89), swash_core=(255, 225, 200),
        feather=(0.11, 0.16, 0.12),
    ),
}


def render(v, w=W * SS, h=H * SS, word=True, feather=True):
    P = VARIANTS[v]
    img = scene(w, h, P, seed={'a': 7, 'b': 11, 'c': 5}[v])
    X = np.arange(w, dtype=np.float32)[None, :] / w
    Y = np.arange(h, dtype=np.float32)[:, None] / h
    if feather:
        fx, ft, fb = P['feather']
        # a rounded-rectangle fade: it melts into the menu's own banner on all four sides
        ex = np.minimum(X, 1 - X) / fx
        ey = np.minimum(Y / ft, (1 - Y) / fb)
        e = np.clip(np.minimum(ex, ey), 0, 1)
        corner = np.clip(1 - np.hypot(np.clip(1 - ex, 0, 1), np.clip(1 - ey, 0, 1)), 0, 1)
        alpha = smoothstep(0, 1, np.minimum(e, corner) ** 0.9)
    else:
        alpha = np.ones((h, w), np.float32)
    # grain (before the word, so the letters stay clean)
    rng = np.random.default_rng(3)
    img = np.clip(img + (rng.random((h, w, 1)).astype(np.float32) - 0.5) * 0.035, 0, 1)
    # premultiplied composite
    pc = img * alpha[..., None]
    pa = alpha.copy()
    if word:
        layers = neon_word(w, h, P) if P['word'] == 'neon' else block_word(w, h, P)
        for a, col, _ in layers:
            a = np.clip(a, 0, 1)
            a3 = a[..., None]
            pc = col * a3 + pc * (1 - a3)
            pa = a + pa * (1 - a)
    out = np.zeros((h, w, 4), np.float32)
    out[..., :3] = np.clip(pc, 0, 1)
    out[..., 3] = np.clip(pa, 0, 1)
    im = Image.fromarray((out * 255 + 0.5).astype(np.uint8), 'RGBa')
    return im


def finish(im, size):
    return im.resize(size, Image.LANCZOS).convert('RGBA')


# ---------------------------------------------------------------- in-menu preview
def menu_preview(logo, scale=1.0, width=0.25, sw=1920, sh=1080, label='', old=False):
    """The banner and title bar as ui.cpp draws them (Riptide theme, default sizes) at sw x sh."""
    U = sh / 1080.0
    mw, bh, tbh = int(sw * width), int(round(0.088 * sh)), int(round(0.036 * sh))
    rows = 4
    rh = int(round(0.035 * sh))
    tot = bh + tbh + rows * rh
    c = np.zeros((tot, mw, 3), np.float32)
    yy = np.arange(bh, dtype=np.float32)[:, None] / bh
    c[:bh] = rgb((0x0B, 0x2A, 0x4A)) * (1 - yy[..., None]) + rgb((0x07, 0x1A, 0x2E)) * yy[..., None]
    # the three still swells (ui.cpp waves())
    step = max(3, int(5 * U))
    for j in range(3):
        level, amp, ln, ph = 0.40 - 0.11 * j, 6.0 * U - j * U, (230 - 45 * j) * U, 1.7 * j
        col = rgb((0xFF, 0x7A, 0x59)) if j == 1 else rgb((0x22, 0xE6, 0xD2))
        for px in range(0, mw, step):
            t = px / ln * 6.2832 + ph
            hh = bh * level + amp * (math.sin(t) + 0.35 * math.sin(t * 2.1))
            y0 = int(bh - hh)
            c[max(0, y0):bh, px:px + step] = c[max(0, y0):bh, px:px + step] * (1 - 0x16 / 255) + col * (0x16 / 255)
    c[bh:bh + tbh] = rgb((0x07, 0x13, 0x1F))
    c[bh + tbh:] = rgb((0x07, 0x13, 0x1F)) * 0.9
    base = Image.fromarray((c * 255).astype(np.uint8), 'RGB').convert('RGBA')
    # logo: 74% of the banner's height, its aspect, at most 80% of the width, centred
    asp = logo.size[0] / logo.size[1]
    lh = bh * 0.74
    lw = lh * asp
    if lw > mw * 0.8:
        lw = mw * 0.8
        lh = lw / asp
    lg = logo.resize((max(1, int(round(lw))), max(1, int(round(lh)))), Image.LANCZOS)
    base.alpha_composite(lg, (int((mw - lw) / 2), int((bh - lh) / 2)))
    d = ImageDraw.Draw(base)
    fs = int(round(0.0125 * sh))
    f = ImageFont.truetype(os.path.join(FONTS, 'seguisb.ttf'), fs)
    d.text((int(10 * U), bh - int(13 * U) - fs * 0.55), 'Story Mode', font=f, fill=(169, 194, 209, 192))
    d.text((mw - int(10 * U) + 1, bh - int(13 * U) - fs * 0.55 + 1), 'v1.18.0', font=f, fill=(0, 0, 0, 144), anchor='ra')
    d.text((mw - int(10 * U), bh - int(13 * U) - fs * 0.55), 'v1.18.0', font=f, fill=(91, 227, 138, 255), anchor='ra')
    # accent line along the banner's bottom
    for x in range(mw):
        t = x / max(1, mw - 1)
        col = tuple(int(a * (1 - t) + b * t) for a, b in zip((0x22, 0xE6, 0xD2), (0xFF, 0x7A, 0x59))) + (255,)
        d.line((x, bh - max(1, int(2 * U)), x, bh - 1), fill=col)
    ft = ImageFont.truetype(os.path.join(FONTS, 'seguisb.ttf'), int(0.022 * sh))
    d.rectangle((int(0.012 * sh * 16 / 9), bh + int(9 * U), int(0.012 * sh * 16 / 9) + int(4 * U), bh + tbh - int(7 * U)), fill=(0xFF, 0x7A, 0x59))
    d.text((int(0.012 * sh * 16 / 9) + int(12 * U), bh + tbh / 2), 'Main Menu', font=ft, fill=(227, 241, 248), anchor='lm')
    fr = ImageFont.truetype(os.path.join(FONTS, 'seguisb.ttf'), int(0.018 * sh))
    for i, t in enumerate(['Player', 'Vehicles', 'Weapons', 'World']):
        y = bh + tbh + i * rh
        if i == 0:
            sel = Image.new('RGBA', (mw, rh), (0x22, 0xE6, 0xD2, 60))
            base.alpha_composite(sel, (0, y))
        d.text((int(0.012 * sh * 16 / 9) + int(8 * U), y + rh / 2), t, font=fr, fill=(227, 241, 248), anchor='lm')
    # rounded top corners (12 px at 1080p) on a dark game-ish backdrop
    bg = Image.new('RGBA', (mw + 40, tot + 40), (38, 44, 40, 255))
    g = ImageDraw.Draw(bg)
    for yy_ in range(tot + 40):  # a fake blurry game behind it
        g.line((0, yy_, mw + 40, yy_), fill=(60 + yy_ // 6 % 20, 70, 62, 255))
    mask = Image.new('L', (mw, tot), 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, mw - 1, tot + 20), radius=int(12 * U), fill=255)
    bg.paste(base, (20, 20), mask)
    return bg


def stack(images, pad=16, bgc=(24, 24, 28)):
    wmax = max(i.size[0] for i in images)
    tot = sum(i.size[1] for i in images) + pad * (len(images) + 1)
    out = Image.new('RGBA', (wmax + pad * 2, tot), bgc + (255,))
    y = pad
    for i in images:
        out.alpha_composite(i.convert('RGBA'), (pad, y))
        y += i.size[1] + pad
    return out


def main():
    which = sys.argv[1] if len(sys.argv) > 1 else 'all'
    vs = list(VARIANTS) if which == 'all' else [which]
    for v in vs:
        big = render(v)
        logo = finish(big, (W, H))
        logo.save(os.path.join(HERE, f'riptide-logo-{v}.png'))
        # full size on a navy card like the banner, so the feathering is visible
        card = Image.new('RGBA', logo.size, (0x0A, 0x24, 0x40, 255))
        card.alpha_composite(logo)
        card.save(os.path.join(HERE, f'preview-{v}-full.png'))
        m1 = menu_preview(logo, sw=1920, sh=1080)
        m2 = menu_preview(logo, sw=3840, sh=2160)
        m1.save(os.path.join(HERE, f'preview-{v}-menu-1080p.png'))
        m2.save(os.path.join(HERE, f'preview-{v}-menu-4k.png'))
        # 1080p blown up 2x (nearest) to judge the real pixels
        m1.resize((m1.size[0] * 2, m1.size[1] * 2), Image.NEAREST).save(os.path.join(HERE, f'preview-{v}-menu-1080p-x2.png'))
        print('wrote', v, VARIANTS[v]['name'])
    if FINAL in vs:
        Image.open(os.path.join(HERE, f'riptide-logo-{FINAL}.png')).save(os.path.join(HERE, 'riptide-logo.png'))
        print('riptide-logo.png <- variant', FINAL)


if __name__ == '__main__':
    main()
