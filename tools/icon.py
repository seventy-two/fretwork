#!/usr/bin/env python3
"""icon.py [OUT.ico]: draws Shredline's icon and writes src/app.ico.

The mark is an S cut like a bolt: a bar running in from the right, a
stroke down across, a bar running out to the left, both bars tapering to a
point. The same outline is in App::drawMark (src/app_chrome.cpp) and in the
favicon of web/shell.html; change all three together. Needs Pillow.
"""
import io
import struct
import sys

from PIL import Image, ImageChops, ImageDraw, ImageFilter

# The outline on a 32-unit square, clockwise from the top bar's point.
MARK = [(29.5, 5.5), (15.1, 11.0), (26.0, 26.5), (2.5, 26.5), (16.9, 21.0), (6.0, 5.5)]
SIZES = [16, 24, 32, 48, 64, 128, 256]
GROUND_TOP, GROUND_FOOT = (0x23, 0x26, 0x30), (0x12, 0x13, 0x18)
MARK_TOP, MARK_FOOT = (0xE4, 0xDA, 0xFF), (0x8B, 0x5C, 0xF6)
GLOW = (0xA7, 0x8B, 0xFA)


def gradient(n, top, foot, y0=0.0, y1=1.0):
    """A square image shading from top (at y0 of its height) to foot (at y1)."""
    col = Image.new("RGB", (1, n))
    for y in range(n):
        t = min(1.0, max(0.0, (y / max(1, n - 1) - y0) / (y1 - y0)))
        col.putpixel((0, y), tuple(round(a + (b - a) * t) for a, b in zip(top, foot)))
    return col.resize((n, n))


def rounded(n, r):
    """A mask: a square with its corners rounded."""
    m = Image.new("L", (n, n), 0)
    d = ImageDraw.Draw(m)
    d.rectangle([r, 0, n - 1 - r, n - 1], fill=255)
    d.rectangle([0, r, n - 1, n - 1 - r], fill=255)
    for x in (0, n - 1 - 2 * r):
        for y in (0, n - 1 - 2 * r):
            d.ellipse([x, y, x + 2 * r, y + 2 * r], fill=255)
    return m


def draw(size):
    """The icon at one size, drawn large and brought down."""
    ss = max(4, 1024 // size)  # supersampling
    n = size * ss
    # Small sizes give the mark more of the square, so it stays readable.
    grow = 1.14 if size <= 24 else 1.04 if size <= 48 else 1.0
    pts = [((x - 16) * grow + 16, (y - 16) * grow + 16) for x, y in MARK]
    pts = [(x * n / 32, y * n / 32) for x, y in pts]

    ground = rounded(n, round(n * 0.14))
    im = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    im.paste(gradient(n, GROUND_TOP, GROUND_FOOT), (0, 0), ground)
    # A line of light inside the top edge and a faint rim all round.
    rim = ImageChops.subtract(ground, rounded(n, round(n * 0.14)).resize((n - 2 * ss, n - 2 * ss)).crop((-ss, -ss, n - ss, n - ss)))
    im.paste(Image.new("RGB", (n, n), (255, 255, 255)), (0, 0), rim.point(lambda v: v * 22 // 255))

    mark = Image.new("L", (n, n), 0)
    ImageDraw.Draw(mark).polygon(pts, fill=255)
    # Light round the mark, kept inside the square.
    if size >= 32:
        halo = ImageChops.multiply(mark.filter(ImageFilter.GaussianBlur(n * 0.07)), ground)
        im.paste(Image.new("RGB", (n, n), GLOW), (0, 0), halo.point(lambda v: v * 120 // 255))
    im.paste(gradient(n, MARK_TOP, MARK_FOOT, 0.2, 0.85), (0, 0), mark)
    return im.resize((size, size), Image.LANCZOS)


def write_ico(path, images):
    """An .ico holding each image as a PNG, as the old icon did."""
    blobs = []
    for im in images:
        buf = io.BytesIO()
        im.save(buf, "PNG", optimize=True)
        blobs.append(buf.getvalue())
    out = struct.pack("<HHH", 0, 1, len(images))
    offset = 6 + 16 * len(images)
    for im, blob in zip(images, blobs):
        side = im.width if im.width < 256 else 0
        out += struct.pack("<BBBBHHII", side, side, 0, 0, 0, 32, len(blob), offset)
        offset += len(blob)
    with open(path, "wb") as f:
        f.write(out + b"".join(blobs))


if __name__ == "__main__":
    out = sys.argv[1] if len(sys.argv) > 1 else "src/app.ico"
    write_ico(out, [draw(s) for s in SIZES])
    print("wrote", out)
