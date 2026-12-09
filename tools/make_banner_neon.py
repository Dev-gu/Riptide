# Draws Riptide's header wordmark (data\logo.png, 1280x337, transparent) as a neon sign: "Riptide" in a bold
# script, a white-hot tube with a hot pink rim and a magenta / violet glow, and a neon swash underneath.
# Based on the neon script look Dev-gu sent (2026-12-09). Run: python tools\make_banner_neon.py (Pillow, Windows fonts)
import math
import os

from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

W, H = 1280, 337
OUT = os.path.join(os.path.dirname(__file__), '..', 'data', 'riptide-logo.png')
FONT = r'C:\Windows\Fonts\segoescb.ttf'
TEXT = 'Riptide'


def skew(im, k):
    w, h = im.size
    extra = int(abs(k) * h) + 2
    return im.transform((w + extra, h), Image.AFFINE, (1, k, -k * h, 0, 1, 0), Image.BICUBIC)


def colour(mask, rgb, gain=1.0):
    im = Image.new('RGBA', mask.size, rgb + (0,))
    im.putalpha(mask.point(lambda v: min(255, int(v * gain))))
    return im


def glow(mask, rgb, radius, gain):
    return colour(mask.filter(ImageFilter.GaussianBlur(radius)), rgb, gain)


def swash_mask(w, h, x0, x1, y, depth, thick):
    """A tapered brush stroke from x0 to x1 that dips `depth` px and lifts at the right end."""
    m = Image.new('L', (w, h), 0)
    d = ImageDraw.Draw(m)
    n = 220
    for i in range(n):
        t = i / (n - 1)
        x = x0 + (x1 - x0) * t
        yy = y + math.sin(t * math.pi) * depth * 0.55 - (t ** 3) * depth * 1.1
        r = thick * (0.25 + 0.75 * math.sin(min(1.0, t * 1.15) * math.pi) ** 0.6)
        d.ellipse((x - r, yy - r, x + r, yy + r), fill=255)
    return m


def main():
    font = ImageFont.truetype(FONT, 190)
    box = font.getbbox(TEXT)
    tw, th = box[2] - box[0], box[3] - box[1]
    pad = 60
    mask = Image.new('L', (tw + pad * 2, th + pad * 2), 0)
    ImageDraw.Draw(mask).text((pad - box[0], pad - box[1]), TEXT, font=font, fill=255)
    mask = skew(mask, 0.12)
    mask = mask.filter(ImageFilter.MaxFilter(5))  # a fuller tube

    # Fit the word into the banner, leaving room for the swash and the glow.
    scale = min((W - 100) / mask.size[0], (H - 50) / mask.size[1])
    mask = mask.resize((int(mask.size[0] * scale), int(mask.size[1] * scale)), Image.LANCZOS)
    full = Image.new('L', (W, H), 0)
    ox = (W - mask.size[0]) // 2
    oy = (H - mask.size[1]) // 2 - 22
    full.paste(mask, (ox, oy))

    core = full.filter(ImageFilter.MinFilter(7))                     # the white-hot middle of the tube
    rim = ImageChops.subtract(full, core)                            # its coloured skin

    # The swash under the word: from under the R to past the e.
    sw = swash_mask(W, H, ox + 70, ox + mask.size[0] - 40, oy + mask.size[1] - 14, 24, 6)
    sw_core = sw.filter(ImageFilter.MinFilter(5))
    sw_rim = ImageChops.subtract(sw, sw_core)

    canvas = Image.new('RGBA', (W, H), (0, 0, 0, 0))
    both = ImageChops.lighter(full, sw)
    for rgb, r, g in [((120, 40, 255), 38, 1.2), ((200, 40, 220), 20, 1.6), ((255, 60, 170), 9, 2.0)]:
        canvas = Image.alpha_composite(canvas, glow(both, rgb, r, g))
    canvas = Image.alpha_composite(canvas, colour(rim, (255, 70, 175)))
    canvas = Image.alpha_composite(canvas, colour(core, (255, 214, 240)))
    canvas = Image.alpha_composite(canvas, glow(core, (255, 255, 255), 2, 0.9))
    canvas = Image.alpha_composite(canvas, colour(sw_rim, (255, 120, 90)))      # the swash runs warmer: sunset on the water
    canvas = Image.alpha_composite(canvas, colour(sw_core, (255, 200, 170)))

    # Trim the empty margin so the word fills the header (the menu fits the image by its aspect).
    a = canvas.split()[3].point(lambda v: 255 if v > 90 else 0)
    l, t, r, b = a.getbbox()
    canvas = canvas.crop((max(0, l - 12), max(0, t - 2), min(W, r + 12), min(H, b + 2)))
    canvas.save(OUT)
    prev = Image.new('RGBA', canvas.size, (12, 14, 30, 255))
    prev = Image.alpha_composite(prev, canvas)
    prev.save(os.path.join(os.path.dirname(__file__), 'banner_preview.png'))
    print('wrote', os.path.abspath(OUT))


if __name__ == '__main__':
    main()
