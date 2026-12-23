# Draws the Superhuman mod's header (superhuman/data/superhuman-logo.png, transparent): slanted capitals in Riptide's
# aqua and coral with speed lines. Run: python tools/make_superhuman_logo.py FONT.ttf (Pillow; made with Inter SemiBold Italic).
import os
import sys

from PIL import Image, ImageDraw, ImageFilter, ImageFont

W, H = 1280, 250
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'superhuman', 'data', 'superhuman-logo.png')
AQUA, CORAL = (34, 230, 210), (255, 122, 89)


def layer(mask, rgb, gain=1.0):
    im = Image.new('RGBA', mask.size, rgb + (0,))
    im.putalpha(mask.point(lambda v: min(255, int(v * gain))))
    return im


def main():
    font = ImageFont.truetype(sys.argv[1], 176)
    word = Image.new('L', (W, H), 0)
    box = font.getbbox('SUPERHUMAN', stroke_width=5)
    at = ((W - box[2] - box[0]) // 2, (H - box[3] - box[1]) // 2 - 4)
    ImageDraw.Draw(word).text(at, 'SUPERHUMAN', font=font, fill=255, stroke_width=5, stroke_fill=255)
    if box[2] - box[0] > W - 40:
        k = (W - 60) / (box[2] - box[0])
        big = Image.new('L', (box[2] - box[0] + 20, H), 0)
        ImageDraw.Draw(big).text((10 - box[0], at[1]), 'SUPERHUMAN', font=font, fill=255, stroke_width=5, stroke_fill=255)
        small = big.resize((int(big.width * k), int(H * k)), Image.LANCZOS)
        word = Image.new('L', (W, H), 0)
        word.paste(small, ((W - small.width) // 2, (H - small.height) // 2))
    out = Image.new('RGBA', (W, H), (0, 0, 0, 0))
    out.alpha_composite(layer(word.filter(ImageFilter.GaussianBlur(14)), AQUA, 0.9))
    off = Image.new('L', (W, H), 0)
    off.paste(word, (7, 7))
    out.alpha_composite(layer(off, CORAL))
    face = Image.new('RGBA', (W, H), (0, 0, 0, 0))
    d = ImageDraw.Draw(face)
    top, bottom = word.getbbox()[1], word.getbbox()[3]
    for y in range(H):
        t = min(1, max(0, (y - top) / (bottom - top)))
        d.line((0, y, W, y), fill=tuple(int(255 + (c - 255) * t ** 1.6) for c in AQUA) + (255,))
    cut = word.copy()
    c = ImageDraw.Draw(cut)
    for i in range(3):  # speed lines through the lower half
        y = int(top + (bottom - top) * (0.60 + 0.13 * i))
        c.line((0, y, W, y), fill=0, width=3 + i)
    face.putalpha(cut)
    out.alpha_composite(face)
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    out.save(OUT)


if __name__ == '__main__':
    main()
