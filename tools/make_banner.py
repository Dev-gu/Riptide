# Draws Riptide's header wordmark (data\banner.png, 1280x337, transparent): "RIPTIDE" in a heavy slanted face,
# filled top to bottom with sea foam to deep teal, a navy outline and drop shadow, riding a sunset-coloured wave.
# Run: python tools\make_banner.py   (needs Pillow and the Windows fonts)
import math
import os

from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

W, H = 1280, 337
OUT = os.path.join(os.path.dirname(__file__), '..', 'data', 'banner.png')
FONT = r'C:\Windows\Fonts\impact.ttf'
TEXT = 'RIPTIDE'


def vgrad(w, h, stops):
    """A vertical gradient through (t, (r, g, b)) stops."""
    im = Image.new('RGBA', (w, h))
    px = im.load()
    for y in range(h):
        t = y / max(1, h - 1)
        for i in range(len(stops) - 1):
            t0, c0 = stops[i]
            t1, c1 = stops[i + 1]
            if t0 <= t <= t1:
                k = (t - t0) / max(1e-6, t1 - t0)
                c = tuple(int(c0[j] + (c1[j] - c0[j]) * k) for j in range(3))
                break
        for x in range(w):
            px[x, y] = c + (255,)
    return im


def hgrad(w, h, stops):
    return vgrad(h, w, stops).rotate(90, expand=True).transpose(Image.FLIP_TOP_BOTTOM)


def skew(im, k):
    """Italic slant: shifts each row right by k * (distance from the bottom)."""
    w, h = im.size
    extra = int(abs(k) * h) + 2
    return im.transform((w + extra, h), Image.AFFINE, (1, k, -k * h, 0, 1, 0), Image.BICUBIC)


def main():
    font = ImageFont.truetype(FONT, 232)
    box = font.getbbox(TEXT)
    tw, th = box[2] - box[0], box[3] - box[1]
    pad = 30
    mask = Image.new('L', (tw + pad * 2, th + pad * 2), 0)
    ImageDraw.Draw(mask).text((pad - box[0], pad - box[1]), TEXT, font=font, fill=255)
    mask = skew(mask, 0.22)

    fill = vgrad(mask.size[0], mask.size[1], [
        (0.00, (236, 255, 252)),
        (0.30, (110, 246, 232)),
        (0.62, (16, 196, 212)),
        (1.00, (8, 104, 168)),
    ])
    letters = Image.new('RGBA', mask.size, (0, 0, 0, 0))
    letters.paste(fill, (0, 0), mask)

    # Navy outline: the mask grown a few pixels, under the letters.
    outline_mask = mask.filter(ImageFilter.MaxFilter(11))
    outline = Image.new('RGBA', mask.size, (6, 20, 38, 255))
    outline.putalpha(outline_mask)

    # A thin bright edge along the top of each letter (light on the water).
    edge = ImageChops.subtract(mask, ImageChops.offset(mask, 0, 5))
    shine = Image.new('RGBA', mask.size, (255, 255, 255, 0))
    shine.putalpha(edge.point(lambda v: int(v * 0.85)))

    canvas = Image.new('RGBA', (W, H), (0, 0, 0, 0))

    # The wave: a sunset band (gold to coral to pink) under the letters, a crest curling up at the left.
    wave_mask = Image.new('L', (W, H), 0)
    d = ImageDraw.Draw(wave_mask)
    top, bottom = [], []
    for x in range(40, W - 30, 4):
        t = (x - 40) / (W - 70)
        swell = math.sin(t * math.pi * 2.6 + 0.6) * 12 + math.sin(t * math.pi * 7.1) * 4
        y = 250 + swell - 26 * math.exp(-((t - 0.04) / 0.05) ** 2)
        thick = 20 + 16 * math.sin(t * math.pi) ** 0.6
        top.append((x, y))
        bottom.append((x, y + thick))
    d.polygon(top + bottom[::-1], fill=255)
    wave_mask = wave_mask.filter(ImageFilter.GaussianBlur(1.2))
    wave_fill = hgrad(W, H, [
        (0.00, (255, 214, 102)),
        (0.45, (255, 122, 89)),
        (1.00, (255, 64, 129)),
    ])
    wave = Image.new('RGBA', (W, H), (0, 0, 0, 0))
    wave.paste(wave_fill, (0, 0), wave_mask)
    # Foam dots riding the crest.
    foam = ImageDraw.Draw(wave)
    for i in range(40):
        t = 0.02 + i / 39 * 0.95
        x = 40 + t * (W - 70)
        y = 250 + math.sin(t * math.pi * 2.6 + 0.6) * 12 + math.sin(t * math.pi * 7.1) * 4 - 26 * math.exp(-((t - 0.04) / 0.05) ** 2) + 1
        r = 2 + (i % 3 == 0)
        foam.ellipse([x - r, y - r, x + r, y + r], fill=(255, 248, 235, 230))

    shadow = Image.new('RGBA', mask.size, (0, 0, 0, 0))
    shadow.putalpha(outline_mask.filter(ImageFilter.GaussianBlur(10)).point(lambda v: int(v * 0.55)))

    ox = (W - mask.size[0]) // 2
    oy = 4
    canvas.alpha_composite(wave)
    canvas.alpha_composite(shadow, (ox + 10, oy + 12))
    canvas.alpha_composite(outline, (ox, oy))
    canvas.alpha_composite(letters, (ox, oy))
    canvas.alpha_composite(shine, (ox, oy))

    bbox = canvas.getbbox()
    canvas = canvas.crop((max(0, bbox[0] - 8), max(0, bbox[1] - 8), min(W, bbox[2] + 8), min(H, bbox[3] + 8)))
    final = Image.new('RGBA', (W, H), (0, 0, 0, 0))
    scale = min(W / canvas.size[0], H / canvas.size[1])
    canvas = canvas.resize((int(canvas.size[0] * scale), int(canvas.size[1] * scale)), Image.LANCZOS)
    final.alpha_composite(canvas, ((W - canvas.size[0]) // 2, (H - canvas.size[1]) // 2))
    final.save(OUT)
    # A preview on the menu's banner colours, for checking by eye.
    prev = vgrad(W, H, [(0, (12, 44, 74)), (1, (5, 16, 30))])
    prev.alpha_composite(final)
    prev.save(os.path.join(os.path.dirname(__file__), 'banner_preview.png'))
    print('wrote', os.path.abspath(OUT))


if __name__ == '__main__':
    main()
