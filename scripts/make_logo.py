#!/usr/bin/env python3
"""Draws the SPARK3D logo, the app icons and the side picture of the Windows installer as SVG files.

The word SPARK is gold on royal blue. A symbol follows it that reads as 3D: two bursts of sparks start
on the straight edge of a D. Fine sparks and small bursts form its round edge, which is the right side of a 3 too. Only shapes and gradients that Qt's SVG reader knows are used.
"""
import math
import pathlib
import random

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


class Edge:
    """The line where the sparks end, measured along its way: the outer edge first, then the middle bar."""

    def __init__(self):
        self.line = edge_line()
        self.ways = [0]
        for a, b in zip(self.line, self.line[1:]):
            self.ways.append(self.ways[-1] + math.dist(a, b))
        self.bar = self.ways[max(i for i, q in enumerate(self.line) if q[1] < BAR - 0.01)]  # The middle bar starts here.
        self.end = self.ways[-1]

    def at(self, way):
        i = max(1, next((k for k, w in enumerate(self.ways) if w >= way), len(self.ways) - 1))
        k = max(0, min(1, (way - self.ways[i - 1]) / (self.ways[i] - self.ways[i - 1])))
        return tuple(a + (b - a) * k for a, b in zip(self.line[i - 1], self.line[i]))

    def inside(self, point, depth):
        """The point on the way back to the burst that is this deep inside the edge."""
        back = 0
        while back < math.dist(point, BURST) - 5 and min(math.dist(from_burst(point, -back), q) for q in self.line[::3]) < depth:
            back += 0.6
        return from_burst(point, -back)


def spark(start, end, width, widest=0.68):
    """A streak that is thin at both ends."""
    dx, dy = end[0] - start[0], end[1] - start[1]
    d = math.hypot(dx, dy) or 1
    x, y = start[0] + dx * widest, start[1] + dy * widest
    nx, ny = -dy / d * width / 2, dx / d * width / 2
    return [start, (x + nx, y + ny), end, (x - nx, y - ny)]


def small_burst(middle, r, rays, thickness, chance):
    """A star with uneven rays."""
    points, turn = [], chance.random() * 6.28
    for k in range(rays):
        a, half = turn + k * 2 * math.pi / rays, math.pi / rays
        q = r * (0.58 if k % 2 else 1) * (0.8 + 0.4 * chance.random())
        points += [(middle[0] + q * math.cos(a), middle[1] + q * math.sin(a)),
                   (middle[0] + r * thickness * math.cos(a + half), middle[1] + r * thickness * math.sin(a + half))]
    return points


def edge_sparks(edge, chance):
    """The fine sparks of the edge, in two shades."""
    shades, count = ([], []), 74
    for i in range(count):
        way = edge.end * (i + 0.5 + 0.5 * (chance.random() - 0.5)) / count
        end, in_bar = edge.at(way), way > edge.bar
        depth = 14 * (0.36 if in_bar else 1) * (0.75 + 0.6 * chance.random())
        further = 0.3 if in_bar else 5 * chance.random() ** 2 - 1
        shades[i % 2].append(spark(edge.inside(end, depth), from_burst(end, further), 1.9 * (0.8 + 0.5 * chance.random())))
    return shades


def burst_places(edge, chance):
    """Middle and size of the small bursts on the outer edge and on the middle bar."""
    places = []
    for i in range(9):
        middle = from_burst(edge.at(2 + (edge.bar - 4) * i / 8), -1.68)
        places.append((middle, 12 * (1 if i % 2 else 0.78) * (0.9 + 0.2 * chance.random())))
    for i in range(3):
        x, y = edge.at(edge.end - 2 - (edge.end - edge.bar - 12) * i / 2.6)
        places.append(((x, y - 3.2), 12 * (0.72 if i else 0.8)))
    return places


def flying_sparks(edge, chance):
    """Tiny sparks outside the edge, and long ones from the start of the burst."""
    tiny, long = [], []
    for i in range(11):
        x, y = from_burst(edge.at(edge.bar * (i + 0.6) / 11), 6 + 5 * chance.random())
        s = 0.7 + 0.7 * chance.random()
        tiny.append([(x - s, y), (x, y - s), (x + s, y), (x, y + s)])
    for i in range(9):
        a = math.radians(-62 + i * 130 / 8)
        d = (20 if abs(a) > 0.75 else 52) * (0.65 + 0.5 * chance.random())
        long.append(spark(BURST, (BURST[0] + d * math.cos(a), BURST[1] + d * math.sin(a)), 1.3, 0.35))
    return tiny, long


def twice(shapes):
    """The shapes and their mirror images below."""
    return " ".join(polygon(q) + " " + polygon([(x, 100 - y) for x, y in q]) for q in shapes)


def filled(path, fill, dark=0):
    """A filled path. With dark, a dark edge of that width lies behind it."""
    edge = f'<path d="{path}" fill="{EDGE}" stroke="{EDGE}" stroke-width="{dark}" stroke-linejoin="round"/>' if dark else ""
    return edge + f'<path d="{path}" fill="{fill}"/>'


def burst_stars(size):
    return filled(f"{star(*BURST, size)} {star(BURST[0], 100 - BURST[1], size)}", "#ffffff")


def mark_svg():
    """The 3 and the D that share their round edge of sparks."""
    chance = random.Random(4)  # The same drawing every time
    edge = Edge()
    dim, bright = edge_sparks(edge, chance)
    places = burst_places(edge, chance)
    tiny, long = flying_sparks(edge, chance)
    bursts = [small_burst(middle, r, 16, 0.16, chance) for middle, r in places]
    cores = [small_burst(middle, r * 0.42, 8, 0.25, chance) for middle, r in places]
    behind = f'<path d="{twice(dim + bright + bursts)}" fill="{EDGE}" stroke="{EDGE}" stroke-width="1.8" stroke-linejoin="round"/>'
    return (filled(polygon([(0, -1), (6, 2), (6, 98), (0, 101)]), "url(#gold)", 3) + filled(twice(long), "#ffd54a") + behind
            + filled(twice(dim), "#f3b51c") + filled(twice(bright), "#ffd95a") + filled(twice(bursts), "#fff3b4")
            + filled(twice(cores), "#ffffff") + filled(twice(tiny), "#ffe27a") + burst_stars(11))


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
    """The symbol for icons of less than 56 pixels, where fine sparks blur: the same edge from a few strong spikes."""
    edge, spikes, count = Edge(), [], 8

    def inside(point):
        return from_burst(point, -min(14, math.dist(point, BURST) - 4))

    for i in range(count):
        first, tip, last = (edge.at(edge.bar * (i + k) / count) for k in (0.01, 0.5, 0.99))
        spikes.append([inside(first), from_burst(first, -3), from_burst(tip, 12 if i % 2 else 7.2), from_burst(last, -3), inside(last)])
    spikes.append([(38, 50.5), (42, 43), (84, 39), (92, 50.5)])  # The middle bar
    rays = [spark(BURST, (BURST[0] + 40, BURST[1] + dy), 5, 0.3) for dy in (-7, 4)]
    return (filled(polygon([(0, 0), (8, 0), (8, 100), (0, 100)]), "url(#gold)") + filled(twice(rays), "#ffe27a")
            + f'<path d="{twice(spikes)}" fill="url(#gold)" stroke="url(#gold)" stroke-width="1"/>' + burst_stars(13))


def icon(radius, small=False):
    scale, x = (7.7, 150) if small else (7.2, 512 - 7.2 * MARK_WIDTH / 2)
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


def turned(path, count, first=0):
    return "".join(f'<g transform="rotate({first + 360 * i / count:g})">{path}</g>' for i in range(count))


def safe(small=False):
    """The door of a safe, 200 units wide around its middle: a wheel with a burst of sparks. The icon of Spark Vault."""
    chance, line = random.Random(4), 16 if small else 11
    door = (f'<rect x="-92" y="-92" width="184" height="184" rx="26" fill="none" stroke="{EDGE}" stroke-width="{line + 5}"/>'
            f'<rect x="-92" y="-92" width="184" height="184" rx="26" fill="none" stroke="url(#gold)" stroke-width="{line}"/>')
    hinges = "".join(f'<rect x="-112" y="{y}" width="18" height="34" rx="5" fill="url(#gold)"/>' for y in (-62, 28))
    spokes = turned(f'<path d="M0 -18 V-70" stroke="url(#gold)" stroke-width="{line}" stroke-linecap="round"/>'
                    f'<circle cx="0" cy="-70" r="{line * 0.9:g}" fill="#ffdb5c"/>', 4 if small else 8)
    ring = f'<circle cx="0" cy="0" r="48" fill="none" stroke="url(#gold)" stroke-width="{line}"/>'
    if small:
        return door + hinges + spokes + ring + filled(star(0, 0, 34), "#ffffff")
    burst = small_burst((0, 0), 40, 24, 0.2, chance)
    return (door + hinges + spokes + ring + filled(polygon(burst), "#ffe27a", 3)
            + filled(polygon(small_burst((0, 0), 22, 12, 0.25, chance)), "#ffffff"))


def around_middle(stops):
    """The gold of the letters for a drawing whose middle is at 0."""
    return gradient("gold", stops, -100, 100)


def vault_icon(radius, small=False):
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1024 1024" width="1024" height="1024">'
            f'<defs>{around_middle(GOLD)}{gradient("blue", BLUE, 0, 1024)}</defs>'
            f'<rect width="1024" height="1024" rx="{radius}" fill="{SMALL_BLUE if small else 'url(#blue)'}"/>'
            f'<g transform="translate({530 if small else 526} 512) scale({4.1 if small else 3.7})">{safe(small)}</g></svg>\n')


def vault_android_layer():
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 108 108" width="432" height="432"><defs>{around_middle(GOLD)}</defs>'
            f'<g transform="translate(55 54) scale(0.24)">{safe()}</g></svg>\n')


def vault_setup_side():
    """The picture on the left of the installer of Spark Vault."""
    body, width = word()
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 328 628" width="328" height="628">{defs(628)}'
            f'<rect width="328" height="628" fill="url(#blue)"/>'
            f'<svg x="44" y="60" width="240" height="240" viewBox="-120 -120 240 240"><defs>{around_middle(GOLD).replace('"gold"', '"door"')}</defs>'
            f'{safe().replace("#gold", "#door")}</svg><g transform="translate(20 380) scale({280 / width:.4f})">{body}</g></svg>\n')


FILES = {
    "ui/icons/logo.svg": logo(),
    "packaging/app-icon.svg": icon(184),
    "packaging/app-icon-small.svg": icon(184, small=True),
    "packaging/windows/setup-side.svg": setup_side(),
    "packaging/android-icon.svg": android_layer(),
    "packaging/vault-icon.svg": vault_icon(184),
    "packaging/vault-icon-small.svg": vault_icon(184, small=True),
    "packaging/vault-android-icon.svg": vault_android_layer(),
    "packaging/windows/vault-setup-side.svg": vault_setup_side(),
}

if __name__ == "__main__":
    for name, svg in FILES.items():
        (ROOT / name).write_text(svg, encoding="utf-8", newline="\n")
