#!/usr/bin/env python3
"""Draws the SPARK3D logo, the app icons and the side picture of the Windows installer as SVG files.

The letters are gold on royal blue. The D is a burst of sparks that starts at the middle of its
straight left edge. Only shapes and gradients that Qt's SVG reader knows are used.
"""
import math
import pathlib

ROOT = pathlib.Path(__file__).resolve().parent.parent

GOLD = [(0, "#fff3b8"), (0.30, "#ffd23f"), (0.52, "#e9a90c"), (0.60, "#ffdb5c"), (1, "#c98a00")]
BLUE = [(0, "#2f5fe8"), (1, "#1a3aae")]
EDGE = "#0c1f66"


# The space after each letter
GAPS = {"S": 16, "P": 1, "A": 12, "R": 13, "K": 10, "3": 17}

# Where thick lines end, and in which direction. The dark edge goes a little farther there.
ENDS = {
    "S": [(61, 28, 0.316, 0.949), (8.5, 71, -0.270, -0.963)],
    "P": [(11, 100, 0, 1)],
    "R": [(11, 100, 0, 1)],
    "K": [(11, 0, 0, -1), (11, 100, 0, 1)],
    "3": [(8.5, 28, -0.280, 0.960), (24, 48.5, -1, 0), (7, 71, -0.270, -0.963)],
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
    "3": (70, "M8.500 28 C12 16 21 11 33 11 C47 11 56 18 56 29.500 C56 41.500 47 48.500 34 48.500 H24 M34 48.500 C49 48.500 59 56.500 59 69 C59 82 48.500 89 34 89 C20 89 10.500 83.500 7 71", ""),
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


def burst(width=84, rays=19, stem=20, band=31, gap=1.0, thread=1.8, reach=(9, 1, 5, 1), shoulder=9, flash=14, sparks=True):
    """The D: sparks that fly from (0, 50) and are thickest where a D has its lines."""
    def polar(point):
        return math.hypot(point[0], point[1] - 50), math.atan2(point[1] - 50, point[0])

    def text(points):
        return "M" + " L".join(f"{x:.2f} {y:.2f}" for x, y in points) + " Z"

    def at(r, angle, off=0.0):
        return r * math.cos(angle) - off * math.sin(angle), 50 + r * math.sin(angle) + off * math.cos(angle)

    # The straight edge: sparks that fly straight up and down. Halves of them keep the edge straight.
    paths = []
    middle = stem * 0.52
    for y, d in ((0, -1), (100, 1)):
        low = middle - gap / 2, y - d * 20
        paths.append(text([(0, 50), (0, y + d * 6), (middle - gap / 2, y - d * 7), low]))
        r, a = polar((stem, y))
        paths.append(text([(0, 50), (low[0] + gap, low[1]), (low[0] + gap, y - d * 7), (middle * 1.45, y + d),
                           at(r - 8, a, d * gap / 2), at(r - 20, a, d * gap / 2)]))
    dots = []
    for i in range(rays):
        r1, a1 = polar(outline_point(i / rays, width, stem))
        r2, a2 = polar(outline_point((i + 1) / rays, width, stem))
        rm, am = polar(outline_point((i + 0.5) / rays, width, stem))
        am = (a1 + a2) / 2
        g = gap / 2
        k = min(i, rays - 1 - i)
        far = reach[k % len(reach)]
        paths.append(text([(0, 50), at(rm - band - 8, am, -thread / 2), at(r1 - band * 0.70, a1, g), at(r1 - shoulder, a1, g), at(rm + far, am),
                           at(r2 - shoulder, a2, -g), at(r2 - band * 0.70, a2, -g), at(rm - band - 8, am, thread / 2)]))
        if sparks and k % 2 == 0:
            x, y = at(rm + far + (6 if k % 4 else 5), am)
            dots.append((x, y, 2.3 if k % 4 else 1.6))
    q = flash * 0.2
    star = (f"M0 {50 - flash * 1.4} L{q} {50 - q} L{flash * 1.5} 50 L{q} {50 + q} L0 {50 + flash * 1.4} L{-q} {50 + q} L{-flash * 0.6} 50 L{-q} {50 - q} Z") if flash else ""
    return " ".join(paths), dots, star


def burst_svg(outline=4, **options):
    path, dots, star = burst(**options)
    circles = "".join(f'<circle cx="{x:.2f}" cy="{y:.2f}" r="{r}"/>' for x, y, r in dots)
    out = f'<path d="{path}" fill="{EDGE}" stroke="{EDGE}" stroke-width="{outline}" stroke-linejoin="round"/>' if outline else ""
    out += f'<g fill="url(#gold)"><path d="{path}"/>{circles}</g>'
    if star:
        out += f'<path d="{star}" fill="#fffbe6"/>'
    return out


def word():
    x, back, front = 0, [], []
    for letter in "SPARK3":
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
    return "".join(back) + "".join(front) + f'<g transform="translate({x} 0)">{burst_svg()}</g>', x + 80


def defs(height):
    return "<defs>" + gradient("gold", GOLD, 0, 100) + gradient("blue", BLUE, 0, height) + "</defs>"


def logo():
    body, width = word()
    mx, my = 36, 32
    w, h = width + 2 * mx + 6, 100 + 2 * my
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" width="{w}" height="{h}">{defs(h)}'
            f'<rect width="{w}" height="{h}" rx="18" fill="url(#blue)"/><g transform="translate({mx} {my})">{body}</g></svg>\n')


def solid_d():
    """The D for icons of up to 32 pixels: a solid letter that the sparks only cut into pieces."""
    letter = "M0 0 H38 C68 0 86 20 86 50 C86 80 68 100 38 100 H0 Z M23 23 V77 H37 C54 77 62 67 62 50 C62 33 54 23 37 23 Z"
    ends = [(37, -3), (82, 14), (82, 86), (37, 103)]
    cuts = "".join(f'<path d="M0 50 L{x} {y}" stroke="#2450cc" stroke-width="6"/>' for x, y in ends)
    rays = "".join(f'<path d="M0 50 L{x} {y}" stroke="#ffe27a" stroke-width="5"/>' for x, y in [(60, 30), (64, 50), (60, 70)])
    star = '<path d="M0 22 L7 43 L30 50 L7 57 L0 78 Z" fill="#fffbe6"/>'
    return f'<path d="{letter}" fill="url(#gold)" fill-rule="evenodd"/>{cuts}{rays}{star}'


def icon(radius, small=False):
    scale, x = (8.4, 160) if small else (7.2, 180)
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1024 1024" width="1024" height="1024">{defs(1024)}'
            f'<rect width="1024" height="1024" rx="{radius}" fill="{'#2450cc' if small else 'url(#blue)'}"/>'
            f'<g transform="translate({x} {512 - 50 * scale:g}) scale({scale})">{solid_d() if small else burst_svg()}</g></svg>\n')


def android_layer():
    """The upper layer of the Android icon. Launchers may cut off all but the middle 66 of its 108 units."""
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 108 108" width="432" height="432"><defs>{gradient("gold", GOLD, 0, 100)}</defs>'
            f'<g transform="translate(32 29) scale(0.5)">{burst_svg()}</g></svg>\n')


def setup_side():
    """The picture on the left of the Windows installer: the D above, the name below."""
    body, width = word()
    lines = "".join(f'<path d="M-20 {y} L164 {y - 106} L348 {y} M-20 {y - 106} L164 {y} L348 {y - 106}"/>' for y in (520, 560, 600, 640))
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 328 628" width="328" height="628">{defs(628)}'
            f'<rect width="328" height="628" fill="url(#blue)"/><g stroke="#4a6fe0" stroke-width="2" fill="none">{lines}</g>'
            f'<g transform="translate(80 70) scale(2)">{burst_svg()}</g>'
            f'<g transform="translate(20 320) scale({280 / width:.4f})">{body}</g></svg>\n')


FILES = {
    "ui/icons/logo.svg": logo(),
    "packaging/app-icon.svg": icon(184),
    "packaging/app-icon-small.svg": icon(184, small=True),
    "packaging/windows/setup-side.svg": setup_side(),
    "ios/app-icon.svg": icon(0),
    "packaging/android-icon.svg": android_layer(),
}

if __name__ == "__main__":
    for name, svg in FILES.items():
        (ROOT / name).write_text(svg, encoding="utf-8", newline="\n")
