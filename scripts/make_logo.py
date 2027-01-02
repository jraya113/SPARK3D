#!/usr/bin/env python3
"""Draws the Spark Designer logo, the app icons and the side picture of the Windows installer as SVG files.

The name is gold on royal blue, with a spark in its A. The icon is the frame of a cube with a spark at its front corner.
Only shapes and gradients that Qt's SVG reader knows are used.
"""
import math
import pathlib
import random

ROOT = pathlib.Path(__file__).resolve().parent.parent

GOLD = [(0, "#fff3b8"), (0.30, "#ffd23f"), (0.52, "#e9a90c"), (0.60, "#ffdb5c"), (1, "#c98a00")]
BLUE = [(0, "#2f5fe8"), (1, "#1a3aae")]
EDGE = "#0c1f66"
SMALL_BLUE = "#2450cc"


# The space after each letter of SPARK, and after the others
GAPS = {"S": 16, "P": 1, "A": 12, "R": 13, "K": 14}
GAP = 14

# Where thick lines end, and in which direction. The dark edge goes a little farther there.
ENDS = {
    "S": [(61, 28, 0.316, 0.949), (8.5, 71, -0.270, -0.963)],
    "P": [(11, 100, 0, 1)],
    "R": [(11, 100, 0, 1)],
    "K": [(11, 0, 0, -1), (11, 100, 0, 1)],
    "G": [(68, 33, 0.28, 0.96), (43, 57, -1, 0)],
    "U": [(11, 0, 0, -1), (65, 0, 0, -1)],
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
    "D": (78, "M11 11 H34 C55 11 67 26 67 50 C67 74 55 89 34 89 H11 Z", ""),
    "E": (66, "", "M0 0 H60 V22 H22 V39 H54 V60 H22 V78 H61 V100 H0 Z"),
    "I": (22, "", "M0 0 H22 V100 H0 Z"),
    "G": (80, "M68 33 C64 18 54 11 41 11 C22 11 12 26 12 50 C12 74 22 89 42 89 C55 89 65 82 68 71 V57 H43", ""),
    "N": (80, "", "M0 0 H24 L56 58 V0 H78 V100 H55 L22 41 V100 H0 Z"),
    "V": (88, "", "M-1 0 H23 L44 68 L65 0 H89 L57 100 H31 Z"),
    "U": (76, "M11 0 V62 C11 80 21 89 38 89 C55 89 65 80 65 62 V0", ""),
    "L": (58, "", "M0 0 H22 V78 H58 V100 H0 Z"),
    "T": (72, "", "M0 0 H72 V22 H47 V100 H25 V22 H0 Z"),
}


def polygon(points):
    return "M" + " L".join(f"{x:.2f} {y:.2f}" for x, y in points) + " Z"


def star(x, y, s):
    q = s * 0.16
    return polygon([(x, y - s), (x + q, y - q), (x + s, y), (x + q, y + q), (x, y + s), (x - q, y + q), (x - s, y), (x - q, y - q)])


def small_burst(middle, r, rays, thickness, chance):
    """A star with uneven rays."""
    points, turn = [], chance.random() * 6.28
    for k in range(rays):
        a, half = turn + k * 2 * math.pi / rays, math.pi / rays
        q = r * (0.58 if k % 2 else 1) * (0.8 + 0.4 * chance.random())
        points += [(middle[0] + q * math.cos(a), middle[1] + q * math.sin(a)),
                   (middle[0] + r * thickness * math.cos(a + half), middle[1] + r * thickness * math.sin(a + half))]
    return points


def filled(path, fill, dark=0):
    """A filled path. With dark, a dark edge of that width lies behind it."""
    edge = f'<path d="{path}" fill="{EDGE}" stroke="{EDGE}" stroke-width="{dark}" stroke-linejoin="round"/>' if dark else ""
    return edge + f'<path d="{path}" fill="{fill}"/>'


def letters(text, gaps=None):
    """A word in gold letters with dark edges, and its width."""
    x, back, front = 0, [], []
    for letter in text:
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
        x += advance + (gaps or GAPS).get(letter, GAP)
    return "".join(back) + "".join(front), x - (gaps or GAPS).get(text[-1], GAP)


BRAND = 0.74  # SPARK is the brand, and smaller than the name of the program below it.
LINE = 100 * BRAND + 26  # From the top of SPARK to the top of the line below


A_LEFT = 72 + 16 + 70 + 1  # Where the A of SPARK starts


def rays(middle, lengths, between):
    """The outline of a spark with a ray for each length, and the depth of the notches between them."""
    points = []
    for k, length in enumerate(lengths):
        for r, turn in ((length, k), (between, k + 0.5)):
            angle = turn * 2 * math.pi / len(lengths)
            points.append((middle[0] + r * math.sin(angle), middle[1] - r * math.cos(angle)))
    return polygon(points)


def spark_in_a():
    """The spark in the opening of the A: long rays up, down and to the sides, and short ones between them."""
    return f'<g transform="translate({A_LEFT} 0)">{filled(rays((44, 51), [41, 13, 23, 13] * 4, 6.5), "#ffffff", 4)}</g>'


def name_of(program, gaps):
    """SPARK with a spark in its A, above the name of a program. Also the width."""
    below, width = letters(program, gaps)
    return (f'<g transform="translate(1 0) scale({BRAND})">{letters("SPARK")[0]}{spark_in_a()}</g>'
            f'<g transform="translate(0 {LINE:g})">{below}</g>', width)


def name():
    return name_of("DESIGNER", {"D": 13, "E": 12, "G": 14, "N": 14, "S": 15, "I": 15})


def vault_name():
    return name_of("VAULT", {"V": -8, "A": 8, "L": 4})


def defs(height):
    return "<defs>" + gradient("gold", GOLD, 0, 100) + gradient("blue", BLUE, 0, height) + "</defs>"


def logo():
    body, width = name()
    mx, my = 36, 30
    w, h = width + 2 * mx + 6, round(LINE + 100 + 2 * my)
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" width="{w}" height="{h}">{defs(h)}'
            f'<rect width="{w}" height="{h}" rx="18" fill="url(#blue)"/><g transform="translate({mx} {my})">{body}</g></svg>\n')


def cube(small=False):
    """The edges of a cube, seen from a corner, with a spark at that corner. Its middle is at 0. For small icons the
    edges are thicker, and the spark has four rays."""
    size, edge = (390, 110) if small else (372, 74)
    corners = [(size * math.sin(math.pi * k / 3), -size * math.cos(math.pi * k / 3)) for k in range(6)]
    lines = polygon(corners) + " " + " ".join(f"M0 0 L{corners[k][0]:.1f} {corners[k][1]:.1f}" for k in (1, 3, 5))
    spark = (filled(rays((0, 0), [290] * 4, 90), "#ffffff", 22) if small
             else filled(rays((0, 0), [255, 95, 150, 95] * 4, 46), "#ffffff", 10))
    return "".join(f'<path d="{lines}" fill="none" stroke="{color}" stroke-width="{width}" stroke-linecap="round" stroke-linejoin="round"/>'
                   for color, width in ((EDGE, edge + 26), ("url(#cube)", edge))) + spark


CUBE_GOLD = gradient("cube", GOLD, -402, 388)


def icon(radius, small=False):
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1024 1024" width="1024" height="1024">'
            f'<defs>{CUBE_GOLD}{gradient("blue", BLUE, 0, 1024)}</defs>'
            f'<rect width="1024" height="1024" rx="{radius}" fill="{SMALL_BLUE if small else 'url(#blue)'}"/>'
            f'<g transform="translate(512 512)">{cube(small)}</g></svg>\n')


def android_layer():
    """The upper layer of the Android icon. Launchers may cut off all but the middle 66 of its 108 units."""
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 108 108" width="432" height="432"><defs>{CUBE_GOLD}</defs>'
            f'<g transform="translate(54 54) scale(0.073)">{cube()}</g></svg>\n')


def setup_side():
    """The picture on the left of the Windows installer: the symbol above, the name below."""
    body, width = name()
    lines = "".join(f'<path d="M-20 {y} L164 {y - 106} L348 {y} M-20 {y - 106} L164 {y} L348 {y - 106}"/>' for y in (520, 560, 600, 640))
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 328 628" width="328" height="628">{defs(628)}{CUBE_GOLD}'
            f'<rect width="328" height="628" fill="url(#blue)"/><g stroke="#4a6fe0" stroke-width="2" fill="none">{lines}</g>'
            f'<g transform="translate(164 156) scale(0.3)">{cube()}</g>'
            f'<g transform="translate(20 316) scale({280 / width:.4f})">{body}</g></svg>\n')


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
    body, width = vault_name()
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 328 628" width="328" height="628">{defs(628)}'
            f'<rect width="328" height="628" fill="url(#blue)"/>'
            f'<svg x="44" y="60" width="240" height="240" viewBox="-120 -120 240 240"><defs>{around_middle(GOLD).replace('"gold"', '"door"')}</defs>'
            f'{safe().replace("#gold", "#door")}</svg><g transform="translate(44 350) scale({240 / width:.4f})">{body}</g></svg>\n')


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
