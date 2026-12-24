#!/usr/bin/env python3
"""Draws the SPARK3D logo, the app icons and the side picture of the Windows installer as SVG files.

The word SPARK is gold on royal blue. A symbol follows it that reads as 3D: two bursts of sparks form
a 3, and their longest sparks the D around it. Only shapes and gradients that Qt's SVG reader knows are used.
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


def outline_point(t, width, stem):
    """A point on the outline of a D without its left edge; t runs from 0 (top) to 1 (bottom)."""
    flat = width * 0.44 - stem
    a, b = width - stem - flat, 50
    arc = math.pi * math.sqrt((a * a + b * b) / 2)
    s = t * (2 * flat + arc)
    if s < flat:
        return stem + s, 0
    if s > flat + arc:
        return stem + 2 * flat + arc - s, 100
    angle = (s - flat) / arc * math.pi
    return stem + flat + a * math.sin(angle), 50 - b * math.cos(angle)


def polygon(points):
    return "M" + " L".join(f"{x:.2f} {y:.2f}" for x, y in points) + " Z"


def star(x, y, s):
    q = s * 0.16
    return polygon([(x, y - s), (x + q, y - q), (x + s, y), (x + q, y + q), (x, y + s), (x - q, y + q), (x - s, y), (x - q, y - q)])


def ray(origin, r, angle, off=0.0):
    """The point at distance r from the origin of a burst, moved sideways by off."""
    return origin[0] + r * math.cos(angle) - off * math.sin(angle), origin[1] + r * math.sin(angle) + off * math.cos(angle)


UPPER, LOWER = (27, 28), (26, 72)  # Where the two bursts start
MARK_WIDTH = 98


def bow(origin, rx, ry, first, last, band, waist):
    """One bow of the 3: a burst whose sparks are thickest near their tips. Angles in degrees."""
    def rim(angle):  # Distance from the origin to an ellipse whose middle is 3 to the right
        dx, dy, e = math.cos(angle) / rx, math.sin(angle) / ry, -3 / rx
        a, b, c = dx * dx + dy * dy, 2 * dx * e, e * e - 1
        return (-b + math.sqrt(b * b - 4 * a * c)) / (2 * a)

    paths = []
    sparks, gap, thread = 16, 0.7, 0.9
    step = (last - first) / sparks
    for i in range(sparks):
        a1, am, a2 = (math.radians(first + step * (i + k)) for k in (0, 0.5, 1))
        r1, rm, r2 = rim(a1), rim(am), rim(a2)
        if math.degrees(am) * waist > 58:  # The middle bar of the 3. Threads would close the bows here.
            paths.append(polygon([ray(origin, rm - band, am), ray(origin, r1 - band * 0.7, a1, gap / 2), ray(origin, r1 - 1.56, a1, gap / 2),
                                  ray(origin, rm + 0.6, am), ray(origin, r2 - 1.56, a2, -gap / 2), ray(origin, r2 - band * 0.7, a2, -gap / 2)]))
            continue
        start = max(rm - band - 4, 2)
        paths.append(polygon([origin, ray(origin, start, am, -thread / 2), ray(origin, r1 - band * 0.75, a1, gap / 2), ray(origin, r1 - 2.6, a1, gap / 2),
                              ray(origin, rm + (0.4 if i % 2 else 3.2), am), ray(origin, r2 - 2.6, a2, -gap / 2),
                              ray(origin, r2 - band * 0.75, a2, -gap / 2), ray(origin, start, am, thread / 2)]))
    return " ".join(paths)


def long_sparks():
    """The D: long sparks of both bursts that end on its outline, and its straight left edge."""
    def polar(origin, t):
        x, y = outline_point(t, 96, 14)
        return math.hypot(x - origin[0], y - origin[1]), math.atan2(y - origin[1], x - origin[0])

    paths, count = [], 11
    for origin, mirrored in ((UPPER, False), (LOWER, True)):
        for i in range(count):
            t = [(i + k) / count / 2 for k in (0, 0.5, 1)]
            (r1, a1), (rm, am), (r2, a2) = (polar(origin, 1 - k if mirrored else k) for k in t)
            g = 0.5 if a2 > a1 else -0.5
            paths.append(polygon([origin, ray(origin, rm * 0.62, am, -0.6), ray(origin, r1 * 0.76, a1, g), ray(origin, r1 - 6, a1, g),
                                  ray(origin, rm + (1 if i % 2 else 6), am), ray(origin, r2 - 6, a2, -g), ray(origin, r2 * 0.76, a2, -g),
                                  ray(origin, rm * 0.62, am, 0.6)]))
    edge = [[(0, -4), (6, 4), (4, 18), (0, 27)], [(7, 5), (10.5, 0), (14, 6), (9, 17), (0, 27), (5, 18)]]
    paths += [polygon(p) for p in edge] + [polygon([(x, 100 - y) for x, y in p]) for p in edge]
    return " ".join(paths + [polygon([(0, 27), (5, 38), (5, 62), (0, 73)])])


def mark_svg():
    """The 3 inside the D: two bursts of sparks make the 3, and their longest sparks the D."""
    def painted(path, fill, edge):
        return (f'<path d="{path}" fill="{EDGE}" stroke="{EDGE}" stroke-width="{edge}" stroke-linejoin="round"/>'
                f'<path d="{path}" fill="{fill}"/>')

    three = bow(UPPER, 29, 21, -155, 118, 11, 1) + " " + bow(LOWER, 32, 22, -118, 155, 11.5, -1)
    return (painted(long_sparks(), "url(#gold)", 3) + painted(three, "#fff0a8", 2)
            + f'<path d="{star(*UPPER, 10)} {star(*LOWER, 10)}" fill="#ffffff"/>')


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
    """The picture on the left of the Windows installer: the D above, the name below."""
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
