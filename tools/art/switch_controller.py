import json
import sys

from PIL import Image, ImageChops, ImageDraw, ImageFilter

SCALE = 4
SIZE = 256
ROWS = [56.5, 76.5, 96.5, 116.5, 137.5, 156.5, 177.5, 197.5, 217.5]
LEFT_EDGE, RIGHT_EDGE = 15, 241
LINE = (255, 255, 255, 128)
LINE_WIDTH = 2
GAP = 2.5
OUTLINE = 9
OUTLINE_COLOR = (220, 220, 226, 150)
BODY_ALPHA = 0.9
PLACEMENT = {'console': (26, 204, 59), 'pair': (44, 168, 50)}
LEFT = ['L', 'ZL', 'minus', 'stick_left_move', 'stick_left_press', 'dpad_up', 'dpad_left', 'dpad_down', 'dpad_right']
RIGHT = ['R', 'ZR', 'plus', 'Y', 'B', 'A', 'X', 'stick_right_press', 'stick_right_move']
CROSSING, BUNDLE, COLLISION = 30, 70, 1000


def load(render_path, anchors_path, layout):
    render = Image.open(render_path).convert('RGBA')
    x0, y0, x1, y1 = render.split()[3].point(lambda v: 255 if v > 20 else 0).getbbox()
    left, width, top = PLACEMENT[layout]
    scale = width / (x1 - x0)
    ox, oy = left - x0 * scale, top - y0 * scale
    data = json.load(open(anchors_path))
    anchors = {k: (x * scale + ox, y * scale + oy) for k, (x, y) in data['anchors'].items()}
    boxes = {k: [b[0] * scale + ox, b[1] * scale + oy, b[2] * scale + ox, b[3] * scale + oy] for k, b in data['boxes'].items()}
    for shoulder, trigger in (('L', 'ZL'), ('R', 'ZR')):
        boxes[trigger][3] = min(boxes[trigger][3], boxes[shoulder][1] + 1)
    cm = width / (24.2 if layout == 'console' else 3.4 + 2 * 3.57)
    radii = {'minus': 0.35, 'plus': 0.35, 'stick_left': 1.0, 'stick_right': 1.0, 'L': 0.0, 'R': 0.0, 'ZL': 0.0, 'ZR': 0.0}
    radius = {k: radii.get(k, 0.4) * cm for k in anchors}
    for k in anchors:
        if k.endswith(('_move', '_press')):
            radius[k] = 0.0
    screen = (left + 3.6 * cm, top + 0.6 * cm, left + width - 3.6 * cm, top + 9.6 * cm) if layout == 'console' else None
    return render, (x0, y0, x1, y1), scale, (ox, oy), anchors, radius, boxes, screen


def segments(path):
    return list(zip(path, path[1:]))


def horizontal(seg):
    return seg[0][1] == seg[1][1]


def cross(a, b):
    if horizontal(a) == horizontal(b):
        return None
    h, v = (a, b) if horizontal(a) else (b, a)
    hx0, hx1 = sorted((h[0][0], h[1][0]))
    vy0, vy1 = sorted((v[0][1], v[1][1]))
    x, y = v[0][0], h[0][1]
    if hx0 < x < hx1 and vy0 < y < vy1:
        return (x, y, h)
    return None


def near(a, b):
    if horizontal(a) != horizontal(b):
        return False
    k = 1 if horizontal(a) else 0
    if abs(a[0][k] - b[0][k]) >= 4:
        return False
    lo_a, hi_a = sorted((a[0][1 - k], a[1][1 - k]))
    lo_b, hi_b = sorted((b[0][1 - k], b[1][1 - k]))
    return min(hi_a, hi_b) - max(lo_a, lo_b) > 1


def trimmed(seg, by):
    (x0, y0), (x1, y1) = seg
    length = abs(x1 - x0) + abs(y1 - y0)
    if length <= by:
        return None
    t = (length - by) / length
    return ((x0, y0), (x0 + (x1 - x0) * t, y0 + (y1 - y0) * t))


def hits_circle(seg, c, r):
    (x0, y0), (x1, y1) = seg
    if y0 == y1:
        lo, hi = sorted((x0, x1))
        return abs(y0 - c[1]) < r + 1.5 and lo - r < c[0] < hi + r
    lo, hi = sorted((y0, y1))
    return abs(x0 - c[0]) < r + 1.5 and lo - r < c[1] < hi + r


def hits_rect(seg, rect):
    (x0, y0), (x1, y1) = seg
    lo_x, hi_x = sorted((x0, x1))
    lo_y, hi_y = sorted((y0, y1))
    return hi_x > rect[0] - 1.5 and lo_x < rect[2] + 1.5 and hi_y > rect[1] - 1.5 and lo_y < rect[3] + 1.5


def own(name, other):
    return name == other or (name.startswith(other) and name.endswith('_press'))


def standalone(path, name, target, obstacles, boxes, screen):
    tx, ty = target
    cost = 8 * (len(path) - 2) + (0.4 * abs(path[1][0] - tx) if len(path) > 2 else 0)
    collisions = 0
    segs = segments(path)
    for i, seg in enumerate(segs):
        cost += 0.05 * (abs(seg[0][0] - seg[1][0]) + abs(seg[0][1] - seg[1][1]))
        check = trimmed(seg, 3) if i == len(segs) - 1 else seg
        if not check:
            continue
        if screen and hits_rect(check, screen):
            collisions += 1
        collisions += sum(1 for other, (c, r) in obstacles.items() if not own(name, other) and hits_circle(check, c, r))
        collisions += sum(1 for other, box in boxes.items() if other != name and hits_rect(check, box))
    return cost + collisions * COLLISION, collisions


def pairwise(a, b):
    crossings = bundles = 0
    for s in segments(a):
        for t in segments(b):
            crossings += bool(cross(s, t))
            bundles += near(s, t)
    return crossings * CROSSING + bundles * BUNDLE, crossings, bundles


def candidates(row, target, r, edge):
    tx, ty = target
    inward = 1 if edge < 128 else -1
    out = []
    if abs(row - ty) < max(r * 0.6, 0.5):
        out.append([(edge, row), (tx - inward * r, row)])
    out.append([(edge, row), (tx, row), (tx, ty + (r if row > ty else -r))])
    reach = abs(tx - edge) + r + 30
    offsets = [r + d for d in range(4, 64, 3)]
    for d in range(4, int(reach), 2):
        lane = edge + inward * d
        if abs(lane - tx) < 1:
            continue
        out.append([(edge, row), (lane, row), (lane, ty), (tx + (r if lane > tx else -r), ty)])
        for o in offsets:
            for ya in (ty - o, ty + o):
                if 4 < ya < SIZE - 4:
                    out.append([(edge, row), (lane, row), (lane, ya), (tx, ya), (tx, ty + (r if ya > ty else -r))])
    return [p for p in out if all(a != b for a, b in segments(p))]


def route(names, anchors, radius, edge, obstacles, boxes, screen):
    options = []
    for row, name in zip(ROWS, names):
        scored = [(standalone(p, name, anchors[name], obstacles, boxes, screen)[0], p)
                  for p in candidates(row, anchors[name], radius[name], edge)]
        scored.sort(key=lambda item: item[0])
        options.append(scored[:400])
    choice = [0] * len(names)

    def total(i, k):
        cost, path = options[i][k]
        return cost + sum(pairwise(path, options[j][choice[j]][1])[0] for j in range(len(names)) if j != i)

    for _ in range(10):
        improved = False
        for i in range(len(names)):
            best_k = min(range(len(options[i])), key=lambda k: total(i, k))
            if best_k != choice[i] and total(i, best_k) < total(i, choice[i]) - 1e-9:
                choice[i], improved = best_k, True
        if not improved:
            break
    paths = [options[i][choice[i]][1] for i in range(len(names))]
    crossings = sum(pairwise(paths[i], paths[j])[1] for i in range(len(paths)) for j in range(i + 1, len(paths)))
    bundles = sum(pairwise(paths[i], paths[j])[2] for i in range(len(paths)) for j in range(i + 1, len(paths)))
    collisions = sum(standalone(p, n, anchors[n], obstacles, boxes, screen)[1] for p, n in zip(paths, names))
    return paths, (crossings, bundles, collisions)


def draw(paths, canvas):
    d = ImageDraw.Draw(canvas)
    all_segments = [(i, seg) for i, path in enumerate(paths) for seg in segments(path)]
    width = LINE_WIDTH * SCALE
    for i, seg in all_segments:
        (x0, y0), (x1, y1) = seg
        gaps = [hit[0] for j, other in all_segments if j != i
                for hit in [cross(seg, other)] if hit and hit[2] is seg] if horizontal(seg) else []
        start = x0
        direction = 1 if x1 > x0 else -1
        for g in sorted(gaps, key=lambda g: direction * g):
            d.line([(start * SCALE, y0 * SCALE), ((g - direction * GAP) * SCALE, y0 * SCALE)], fill=LINE, width=width)
            start = g + direction * GAP
        d.line([(start * SCALE, y0 * SCALE), (x1 * SCALE, y1 * SCALE)], fill=LINE, width=width)
    for path in paths:
        for (x, y) in path[1:-1]:
            h = width / 2
            d.rectangle([x * SCALE - h, y * SCALE - h, x * SCALE + h - 1, y * SCALE + h - 1], fill=LINE)


def debug_view(canvas, left, right, anchors, path):
    debug = canvas.copy()
    d = ImageDraw.Draw(debug)
    colours = [(255, 80, 80), (80, 220, 80), (90, 140, 255), (255, 200, 40), (230, 90, 230), (40, 220, 220),
               (255, 140, 40), (170, 255, 120), (255, 255, 255)]
    for paths, names in ((left, LEFT), (right, RIGHT)):
        for k, (p, name) in enumerate(zip(paths, names)):
            d.line([(x * SCALE, y * SCALE) for x, y in p], fill=colours[k], width=SCALE)
            ex, ey = p[0]
            d.text((ex * SCALE + (4 if ex < 128 else -150), ey * SCALE - 14), name, fill=colours[k])
            cx, cy = anchors[name]
            d.ellipse([cx * SCALE - 4, cy * SCALE - 4, cx * SCALE + 4, cy * SCALE + 4], outline=colours[k], width=2)
    debug.save(path)


def main(render_path, anchors_path, out_path, layout, debug_path=None):
    render, bbox, scale, (ox, oy), anchors, radius, boxes, screen = load(render_path, anchors_path, layout)
    obstacles = {n: (c, radius[n]) for n, c in anchors.items()
                 if not n.endswith(('_move', '_press')) and n not in boxes}
    left, left_stats = route(LEFT, anchors, radius, LEFT_EDGE, obstacles, boxes, screen)
    right, right_stats = route(RIGHT, anchors, radius, RIGHT_EDGE, obstacles, boxes, screen)
    print('left crossings/bundles/collisions', left_stats, 'right', right_stats)
    canvas = Image.new('RGBA', (SIZE * SCALE, SIZE * SCALE), (0, 0, 0, 0))
    x0, y0, x1, y1 = bbox
    body = render.crop(bbox).resize((round((x1 - x0) * scale * SCALE), round((y1 - y0) * scale * SCALE)), Image.LANCZOS)
    body.putalpha(body.split()[3].point(lambda v: round(v * BODY_ALPHA)))
    at = (round((x0 * scale + ox) * SCALE), round((y0 * scale + oy) * SCALE))
    silhouette = Image.new('L', canvas.size, 0)
    silhouette.paste(body.split()[3], at)
    ring = ImageChops.subtract(silhouette.filter(ImageFilter.MaxFilter(OUTLINE * 2 + 1)), silhouette)
    canvas.paste(Image.new('RGBA', canvas.size, OUTLINE_COLOR), (0, 0), ring)
    canvas.alpha_composite(body, at)
    lines = Image.new('RGBA', canvas.size, (0, 0, 0, 0))
    draw(left + right, lines)
    canvas.alpha_composite(lines)
    if debug_path:
        debug_view(canvas, left, right, anchors, debug_path)
    canvas.resize((SIZE, SIZE), Image.LANCZOS).save(out_path)


if __name__ == '__main__':
    main(*sys.argv[1:6])
