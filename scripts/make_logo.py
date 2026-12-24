#!/usr/bin/env python3
"""Draws the SPARK3D logo, the app icons and the side picture of the Windows installer as SVG files.

The word SPARK is gold on royal blue. A symbol follows it that reads as 3D: two bursts of sparks start
on the straight edge of a D, and their thick ends form its round edge, which is the right side of a 3 too. Only shapes and gradients that Qt's SVG reader knows are used.
"""
import math
import pathlib

ROOT = pathlib.Path(__file__).resolve().parent.parent

GOLD = [(0, "#fff3b8"), (0.30, "#ffd23f"), (0.52, "#e9a90c"), (0.60, "#ffdb5c"), (1, "#c98a00")]
BLUE = [(0, "#2f5fe8"), (1, "#1a3aae")]
EDGE = "#0c1f66"
SMALL_BLUE = "#2450cc"


# The space after each letter
GAPS = {"S": 16, "P": 1, "A": 12, "R": 13, "K": 14}

# Where thick lines end, and in which direction. The dark edge goes a little farther there.
ENDS = {
    "S": [(61, 28, 0.316, 0.949), (8.5, 71, -0.270, -0.963)],
    "P": [(11, 100, 0, 1)],
    "R": [(11, 100, 0, 1)],
    "K": [(11, 0, 0, -1), (11, 100, 0, 1)],
}


def gradient(name, stops, y1, y2):
    inner = "".join(f'<stop offset="{o}" stop-color="{c}"/>' for o, c in stops)
    return f'<linearGradient id="{name}" gradientUnits="userSpaceOnUse" x1="0" y1="{y1}" x2="0" y2="{y2}">{inner}</linearGradient>'


# Letters on a height of 100: (advance, thick lines, filled shapes)
STROKE = 22
P_LINE = "M11 100 V11 H38 A21.5 21.5 0 0 1 38 54 H11"
LETTERS = {
    "S": (72, "M61 28 C57 16 48 11 36.500 11 C22 11 12.500 18.500 12.500 30 C12.500 43 24 46.500 36.500 49.500 C50 52.700 61.500 57 61.500 70 C61.500 82 51 89 36.500 89 C22 89 12 83.500 8.500 71", ""),
    "P": (70, P_LINE, ""),
    "A": (88, "", "M31 0 H57 L89 100 H65 L59.500 82 H28.500 L23 100 H-1 Z M44 27 L34.500 62 H53.500 Z"),
    "R": (76, P_LINE, "M27 58 L51 54 L77 100 H51 Z"),
    "K": (82, "M11 0 V100", "M20 47 L54 0 H81 L47 45 L84 100 H57 L32.500 63 L20 79 Z"),
}


def polygon(points):
    return "M" + " L".join(f"{x:.2f} {y:.2f}" for x, y in points) + " Z"


def star(x, y, s):
    q = s * 0.16
    return polygon([(x, y - s), (x + q, y - q), (x + s, y), (x + q, y + q), (x, y + s), (x - q, y + q), (x - s, y), (x - q, y - q)])


BURST = (4, 27)  # Where the upper burst starts, on the straight edge. The lower one is its mirror image.
MARK_WIDTH = 98
BAR = 49.4  # Where the sparks of the upper burst end that form the middle bar of the 3


def edge_line():
    """The line where the sparks of the upper burst end: top, round edge and middle bar, as many short steps."""
    line = [(x, 0) for x in range(47)]
    for i in range(1, 181):
        y = i * 50 / 180
        if y <= BAR:  # The round edge steps back a little in the middle.
            line.append((46 + 50 * math.sqrt(1 - ((y - 50) / 50) ** 2) - 4 * math.exp(-(((y - 50) / 11) ** 2)), y))
    right = line[-1][0]
    steps = int(right - 38)
    return line + [(right - (right - 38) * k / steps, BAR) for k in range(1, steps + 1)]


def from_burst(point, further=0.0, aside=0.0):
    """The point moved away from the start of the burst, and across that direction."""
    dx, dy = point[0] - BURST[0], point[1] - BURST[1]
    d = math.hypot(dx, dy)
    return point[0] + (dx * further - dy * aside) / d, point[1] + (dy * further + dx * aside) / d


def sparks():
    """The upper burst: the thick ends of its sparks, their thin starts, and short sparks around its middle."""
    line = edge_line()
    ways = [0]
    for a, b in zip(line, line[1:]):
        ways.append(ways[-1] + math.dist(a, b))
    bar = ways[max(i for i, q in enumerate(line) if q[1] < BAR - 0.01)]  # The middle bar starts here.

    def at(way):
        i = max(1, next((k for k, w in enumerate(ways) if w >= way), len(ways) - 1))
        k = min(1, (way - ways[i - 1]) / (ways[i] - ways[i - 1]))
        return tuple(a + (b - a) * k for a, b in zip(line[i - 1], line[i]))

    def inside(point, depth):
        """The point on the way back to the burst that is this deep inside the edge."""
        back = 0
        while back < math.dist(point, BURST) - 6 and min(math.dist(from_burst(point, -back), q) for q in line[::2]) < depth:
            back += 0.5
        return from_burst(point, -back)

    ends, starts, count, wide = [], [], 18, 2.2  # The sparks of the bar are wider.
    total = bar + (ways[-1] - bar) / wide
    for i in range(count):
        first, middle, last = (w if w < bar else bar + (w - bar) * wide for w in (total * (i + k) / count for k in (0, 0.5, 1)))
        in_bar = middle > bar
        depth = 14 - 6.5 * min(1, max(0, (middle - bar + 12) / 24))
        short, long = (-0.5, 0) if in_bar else (-2, 3.5 if i % 2 else 0.3)
        a, m, b = at(first), at(middle), at(last)
        start = inside(m, depth + 3)
        ends.append([start, from_burst(inside(a, depth), 0, 0.5), from_burst(from_burst(a, short), 0, 0.5), from_burst(m, long),
                     from_burst(from_burst(b, short), 0, -0.5), from_burst(inside(b, depth), 0, -0.5)])
        if not in_bar:
            half = (0.75 if i % 2 else 0.5)
            thick = tuple(o + (q - o) * 0.55 for o, q in zip(BURST, start))
            starts.append([BURST, from_burst(thick, 0, -half), start, from_burst(thick, 0, half)])
    around = []
    for k in range(9):
        angle, r = math.radians(-78 + k * 19.5), (15, 10)[k % 2]
        around.append([BURST] + [(BURST[0] + q * r * math.cos(angle + t), BURST[1] + q * r * math.sin(angle + t)) for q, t in ((0.45, -0.16), (1, 0), (0.45, 0.16))])
    return ends, starts, around


def mark_svg():
    """The 3 and the D that share their round edge of sparks."""
    def twice(shapes):
        return " ".join(polygon(q) + " " + polygon([(x, 100 - y) for x, y in q]) for q in shapes)

    def painted(path, fill, edge):
        return (f'<path d="{path}" fill="{EDGE}" stroke="{EDGE}" stroke-width="{edge}" stroke-linejoin="round"/>'
                f'<path d="{path}" fill="{fill}"/>')

    ends, starts, around = sparks()
    x, y = BURST
    return (painted(polygon([(0, -1), (7, 2), (7, 98), (0, 101)]), "url(#gold)", 3) + f'<path d="{twice(starts)}" fill="#ffd54a"/>'
            + painted(twice(around), "url(#gold)", 1) + painted(twice(ends), "#fff0a8", 2.4)
            + f'<path d="{star(x, y, 11)} {star(x, 100 - y, 11)}" fill="#ffffff"/>')


def word():
    x, back, front = 0, [], []
    for letter in "SPARK":
        advance, line, shape = LETTERS[letter]
        b = f = ""
        if line:
            b += f'<path d="{line}" fill="none" stroke="{EDGE}" stroke-width="{STROKE + 5}"/>'
            f += f'<path d="{line}" fill="none" stroke="url(#gold)" stroke-width="{STROKE}"/>'
        for ex, ey, dx, dy in ENDS.get(letter, []):
            b += f'<path d="M{ex} {ey} L{ex + 2.5 * dx:.2f} {ey + 2.5 * dy:.2f}" stroke="{EDGE}" stroke-width="{STROKE + 5}"/>'
        if shape:
            b += f'<path d="{shape}" fill="{EDGE}" stroke="{EDGE}" stroke-width="5" fill-rule="evenodd"/>'
            f += f'<path d="{shape}" fill="url(#gold)" fill-rule="evenodd"/>'
        back.append(f'<g transform="translate({x} 0)">{b}</g>')
        front.append(f'<g transform="translate({x} 0)">{f}</g>')
        x += advance + GAPS[letter]
    return "".join(back) + "".join(front) + f'<g transform="translate({x} 0)">{mark_svg()}</g>', x + MARK_WIDTH


def defs(height):
    return "<defs>" + gradient("gold", GOLD, 0, 100) + gradient("blue", BLUE, 0, height) + "</defs>"


def logo():
    body, width = word()
    mx, my = 36, 32
    w, h = width + 2 * mx + 6, 100 + 2 * my
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" width="{w}" height="{h}">{defs(h)}'
            f'<rect width="{w}" height="{h}" rx="18" fill="url(#blue)"/><g transform="translate({mx} {my})">{body}</g></svg>\n')


def small_mark():
    """The symbol for icons of less than 56 pixels, where sparks blur: a solid D with a 3 in it."""
    three = "M25 26 C30 17 38 15 45 16 C58 17 61 26 60 32 C59 41 51 47 40 48 C54 48 64 55 64 67 C64 80 54 85 43 85 C33 85 26 81 22 73"
    rays = "".join(f'<path d="M{x1} {y1} L{x2} {y2}" stroke="{SMALL_BLUE}" stroke-width="4"/>'
                   for x1, y1, x2, y2 in ((70, 24, 88, 14), (74, 50, 102, 50), (70, 76, 88, 86)))
    return (f'<path d="M0 0 H44 C76 0 98 20 98 50 C98 80 76 100 44 100 H0 Z" fill="url(#gold)"/>{rays}'
            f'<path d="{three}" fill="none" stroke="{EDGE}" stroke-width="13"/>')


def icon(radius, small=False):
    scale, x = (8.4, 512 - 8.4 * MARK_WIDTH / 2) if small else (7.2, 512 - 7.2 * MARK_WIDTH / 2)
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1024 1024" width="1024" height="1024">{defs(1024)}'
            f'<rect width="1024" height="1024" rx="{radius}" fill="{SMALL_BLUE if small else 'url(#blue)'}"/>'
            f'<g transform="translate({x} {512 - 50 * scale:g}) scale({scale})">{small_mark() if small else mark_svg()}</g></svg>\n')


def android_layer():
    """The upper layer of the Android icon. Launchers may cut off all but the middle 66 of its 108 units."""
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 108 108" width="432" height="432"><defs>{gradient("gold", GOLD, 0, 100)}</defs>'
            f'<g transform="translate(31 30.5) scale(0.47)">{mark_svg()}</g></svg>\n')


def setup_side():
    """The picture on the left of the Windows installer: the symbol above, the name below."""
    body, width = word()
    lines = "".join(f'<path d="M-20 {y} L164 {y - 106} L348 {y} M-20 {y - 106} L164 {y} L348 {y - 106}"/>' for y in (520, 560, 600, 640))
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 328 628" width="328" height="628">{defs(628)}'
            f'<rect width="328" height="628" fill="url(#blue)"/><g stroke="#4a6fe0" stroke-width="2" fill="none">{lines}</g>'
            f'<g transform="translate(66 70) scale(2)">{mark_svg()}</g>'
            f'<g transform="translate(20 320) scale({280 / width:.4f})">{body}</g></svg>\n')


FILES = {
    "ui/icons/logo.svg": logo(),
    "packaging/app-icon.svg": icon(184),
    "packaging/app-icon-small.svg": icon(184, small=True),
    "packaging/windows/setup-side.svg": setup_side(),
    "packaging/android-icon.svg": android_layer(),
}

if __name__ == "__main__":
    for name, svg in FILES.items():
        (ROOT / name).write_text(svg, encoding="utf-8", newline="\n")
