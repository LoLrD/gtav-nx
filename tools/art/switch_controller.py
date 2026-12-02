import math
import sys

from PIL import Image, ImageDraw

SCALE = 4
SIZE = 256
ROWS = [56, 76, 96, 116, 137, 156, 177, 197, 217]
LINE = (255, 255, 255, 128)
OUTLINE = (255, 255, 255, 210)
BODY = (0, 0, 0, 192)
SCREEN = (0, 0, 0, 235)
BUTTON = (255, 255, 255, 235)
INK = (24, 24, 24, 255)
LEFT_EDGE, RIGHT_EDGE = 15, 241
LEFT_MARK, RIGHT_MARK = 32, 224
LEFT_MARKERS = ['L', 'ZL', 'minus', 'stick L', 'press L', 'up', 'left', 'down', 'right']
RIGHT_MARKERS = ['R', 'ZR', 'plus', 'Y', 'B', 'A', 'X', 'press R', 'stick R']

STROKES = {
    'A': [[(0.0, 1.0), (0.5, 0.0), (1.0, 1.0)], [(0.22, 0.62), (0.78, 0.62)]],
    'B': [[(0.0, 0.0), (0.0, 1.0)], [(0.0, 0.0), (0.62, 0.0), (0.86, 0.12), (0.86, 0.36), (0.62, 0.48), (0.0, 0.48)],
          [(0.62, 0.48), (0.92, 0.6), (0.92, 0.88), (0.66, 1.0), (0.0, 1.0)]],
    'X': [[(0.0, 0.0), (1.0, 1.0)], [(1.0, 0.0), (0.0, 1.0)]],
    'Y': [[(0.0, 0.0), (0.5, 0.5), (1.0, 0.0)], [(0.5, 0.5), (0.5, 1.0)]],
    'L': [[(0.0, 0.0), (0.0, 1.0), (0.85, 1.0)]],
    'R': [[(0.0, 1.0), (0.0, 0.0), (0.62, 0.0), (0.88, 0.13), (0.88, 0.4), (0.62, 0.52), (0.0, 0.52)],
          [(0.5, 0.52), (0.95, 1.0)]],
    'Z': [[(0.0, 0.0), (1.0, 0.0), (0.0, 1.0), (1.0, 1.0)]],
}
WIDTH = {'A': 0.78, 'B': 0.62, 'X': 0.72, 'Y': 0.74, 'L': 0.56, 'R': 0.64, 'Z': 0.66}


def s(v):
    return v * SCALE


def w(v):
    return max(1, round(v * SCALE))


class Canvas:
    def __init__(self):
        self.img = Image.new('RGBA', (s(SIZE), s(SIZE)), (0, 0, 0, 0))
        self.draw = ImageDraw.Draw(self.img)

    def line(self, points, color=LINE, width=2):
        self.draw.line([(s(x), s(y)) for x, y in points], fill=color, width=w(width), joint='curve')

    def rounded(self, box, radius, fill=None, outline=None, width=2):
        x0, y0, x1, y1 = box
        self.draw.rounded_rectangle((s(x0), s(y0), s(x1), s(y1)), radius=w(radius), fill=fill, outline=outline,
                                    width=w(width))

    def circle(self, cx, cy, r, fill=None, outline=None, width=2):
        self.draw.ellipse((s(cx - r), s(cy - r), s(cx + r), s(cy + r)), fill=fill, outline=outline, width=w(width))

    def polygon(self, points, fill):
        self.draw.polygon([(s(x), s(y)) for x, y in points], fill=fill)

    def text(self, cx, cy, label, height, color=INK, stroke=1.2):
        widths = [WIDTH[ch] * height for ch in label]
        gap = height * 0.18
        x = cx - (sum(widths) + gap * (len(label) - 1)) / 2
        for ch, glyph_width in zip(label, widths):
            for path in STROKES[ch]:
                self.line([(x + px * glyph_width, cy - height / 2 + py * height) for px, py in path], color, stroke)
            x += glyph_width + gap


def arrow(c, cx, cy, direction, size):
    angle = {'up': -90, 'right': 0, 'down': 90, 'left': 180}[direction]
    a = math.radians(angle)
    tip = (cx + math.cos(a) * size, cy + math.sin(a) * size)
    back = [(cx + math.cos(a + d) * size * 0.75, cy + math.sin(a + d) * size * 0.75) for d in (2.3, -2.3)]
    c.polygon([tip, back[0], back[1]], INK)


def marker(c, cx, cy, kind):
    if kind in ('A', 'B', 'X', 'Y'):
        c.circle(cx, cy, 6.5, fill=BUTTON)
        c.text(cx, cy, kind, 6.5)
    elif kind in ('L', 'R', 'ZL', 'ZR'):
        half = 7.5 if len(kind) == 1 else 10
        c.rounded((cx - half, cy - 5.5, cx + half, cy + 5.5), 3, fill=BUTTON)
        c.text(cx, cy, kind, 6.5)
    elif kind in ('minus', 'plus'):
        c.rounded((cx - 7.5, cy - 5.5, cx + 7.5, cy + 5.5), 5.5, fill=BUTTON)
        c.line([(cx - 3.5, cy), (cx + 3.5, cy)], INK, 1.6)
        if kind == 'plus':
            c.line([(cx, cy - 3.5), (cx, cy + 3.5)], INK, 1.6)
    elif kind.startswith('stick'):
        c.circle(cx, cy, 6.5, fill=(0, 0, 0, 220), outline=BUTTON, width=1.6)
        for direction in ('up', 'right', 'down', 'left'):
            a = math.radians({'up': -90, 'right': 0, 'down': 90, 'left': 180}[direction])
            c.circle(cx + math.cos(a) * 3.6, cy + math.sin(a) * 3.6, 0.9, fill=BUTTON)
    elif kind.startswith('press'):
        c.circle(cx, cy, 6.5, fill=BUTTON)
        c.circle(cx, cy, 3.6, fill=INK)
        c.circle(cx, cy, 1.6, fill=BUTTON)
    else:
        c.circle(cx, cy, 6, fill=BUTTON)
        arrow(c, cx, cy, kind, 3.6)


def console(c):
    x0, x1, y0, y1 = 46, 210, 101, 172
    joy = 30
    c.rounded((x0 + 6, y0 - 6, x0 + 24, y0 + 4), 3, fill=BODY, outline=OUTLINE, width=1.5)
    c.rounded((x1 - 24, y0 - 6, x1 - 6, y0 + 4), 3, fill=BODY, outline=OUTLINE, width=1.5)
    c.rounded((x0, y0, x0 + joy + 8, y1), 14, fill=BODY, outline=OUTLINE)
    c.rounded((x1 - joy - 8, y0, x1, y1), 14, fill=BODY, outline=OUTLINE)
    c.rounded((x0 + joy, y0, x1 - joy, y1), 3, fill=BODY, outline=OUTLINE)
    c.rounded((x0 + joy + 6, y0 + 6, x1 - joy - 6, y1 - 6), 2, fill=SCREEN, outline=(255, 255, 255, 90), width=1)
    lx, rx = x0 + joy / 2, x1 - joy / 2
    c.line([(lx + 6, y0 + 7), (lx + 11, y0 + 7)], OUTLINE, 1.5)
    c.line([(rx - 11, y0 + 7), (rx - 6, y0 + 7)], OUTLINE, 1.5)
    c.line([(rx - 8.5, y0 + 4.5), (rx - 8.5, y0 + 9.5)], OUTLINE, 1.5)
    c.circle(lx, y0 + 21, 7.5, fill=(0, 0, 0, 230), outline=OUTLINE, width=1.5)
    c.circle(rx, y1 - 21, 7.5, fill=(0, 0, 0, 230), outline=OUTLINE, width=1.5)
    for dx, dy in ((0, -6), (-6, 0), (6, 0), (0, 6)):
        c.circle(lx + dx, y1 - 21 + dy, 2.6, outline=OUTLINE, width=1.2)
        c.circle(rx + dx, y0 + 21 + dy, 2.6, fill=BUTTON)
    c.rounded((lx + 6, y1 - 9, lx + 10, y1 - 5), 0.8, outline=OUTLINE, width=1)
    c.circle(rx - 8, y1 - 7, 2, outline=OUTLINE, width=1)


def main(path):
    c = Canvas()
    console(c)
    for y, kind in zip(ROWS, LEFT_MARKERS):
        c.line([(LEFT_EDGE, y + 0.5), (LEFT_MARK - 8, y + 0.5)])
        marker(c, LEFT_MARK, y + 0.5, kind)
    for y, kind in zip(ROWS, RIGHT_MARKERS):
        c.line([(RIGHT_MARK + 8, y + 0.5), (RIGHT_EDGE, y + 0.5)])
        marker(c, RIGHT_MARK, y + 0.5, kind)
    c.img.resize((SIZE, SIZE), Image.LANCZOS).save(path)


if __name__ == '__main__':
    main(sys.argv[1])
