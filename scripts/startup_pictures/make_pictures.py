#!/usr/bin/env python3
"""Makes the pictures of the startup screen: half a drawing, half a realistic part, with the logo.

    python3 make_pictures.py PROGRAM OUTPUT_FOLDER [NAME ...]

PROGRAM is spark3d_startup_part from the build folder. Without names, it makes all pictures of pictures.json.
README.md says what it needs, and how to add a picture.
"""
import argparse
import io
import json
import math
import subprocess
import sys
import tempfile
from pathlib import Path

import cairosvg
import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont
from scipy import ndimage

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import make_logo  # noqa: E402

WIDTH, HEIGHT = 1640, 960
SCALE = WIDTH / 820  # Sizes in pictures.json and below are for a picture that is 820 wide.
POINTS = 2  # Points of the line drawing for each pixel, in both directions
LEAN = -0.13  # Of the seam
Y, X = np.mgrid[0:HEIGHT, 0:WIDTH].astype(np.float32)


def color(text):
    return np.array([int(text[i:i + 2], 16) for i in (1, 3, 5)], np.float32) / 255


def mix(below, above, amount):
    return below * (1 - amount[..., None]) + np.asarray(above, np.float32) * amount[..., None]


def render(program, part, settings, folder):
    """Runs the program, and returns the start of the names of its files."""
    output = Path(folder) / part
    numbers = {"width": WIDTH, "height": HEIGHT, **settings}
    subprocess.run([str(program), part, str(output), *(f"{k}={v}" for k, v in numbers.items())], check=True)
    return str(output)


# The drawing

def per_pixel(points):
    return points.reshape(HEIGHT, POINTS, WIDTH, POINTS).mean((1, 3))


def differs(values):
    edge = np.zeros(values.shape, bool)
    edge[:, 1:] |= values[:, 1:] != values[:, :-1]
    edge[1:] |= values[1:] != values[:-1]
    return edge


def line(points, radius):
    return per_pixel((ndimage.distance_transform_edt(~points) <= radius).astype(np.float32))


def paper():
    """A blue drawing board with a grid, which starts to the right of the logo."""
    down, across = Y / HEIGHT, X / WIDTH
    board = color("#2f5fe8") * (1 - down[..., None]) + color("#1a3aae") * down[..., None]
    board *= (1 - 0.20 * across)[..., None]
    fade = np.clip((X / SCALE - 255) / 90, 0, 1)
    for step, width, strength in ((16, 0.9, 0.055), (80, 1.2, 0.10)):
        step *= SCALE
        near = np.minimum(np.minimum(X % step, step - X % step), np.minimum(Y % step, step - Y % step))
        board = mix(board, [1, 1, 1], strength * np.clip(width - near, 0, 1) * fade)
    return board


def hidden_edges(file):
    picture = Image.new("L", (WIDTH * 2, HEIGHT * 2))
    draw = ImageDraw.Draw(picture)
    for text in open(file, encoding="ascii"):
        x1, y1, x2, y2 = (float(number) for number in text.split()[1:])
        draw.line([x1 * WIDTH * 2, y1 * HEIGHT * 2, x2 * WIDTH * 2, y2 * HEIGHT * 2], fill=255, width=2)
    return np.asarray(picture.resize((WIDTH, HEIGHT), Image.BOX), np.float32) / 255


def drawing(files, distance, view_angle):
    faces = np.fromfile(files + ".id", np.int32).reshape(HEIGHT * POINTS, WIDTH * POINTS)
    depth = np.fromfile(files + ".z", np.float32).reshape(faces.shape)
    part = faces >= 0
    down, across = np.gradient(depth)
    jump = np.zeros(depth.shape, bool)  # Where a face passes in front of itself
    jump[:, 1:] |= np.abs(depth[:, 1:] - depth[:, :-1]) > 1.2
    jump[1:] |= np.abs(depth[1:] - depth[:-1]) > 1.2
    lines = line(differs(faces) | jump & part, 0.55 * SCALE * POINTS / 2)
    bodies = differs(np.where(part, faces // 4096, -1)) & (np.abs(down) + np.abs(across) > 3)
    outline = line(differs(part) | bodies, 0.95 * SCALE * POINTS / 2)

    # Soft shading by the slopes
    down, across = np.gradient(ndimage.gaussian_filter(depth, 0.8))
    point = distance * 2 * math.tan(math.radians(view_angle / 2)) / (HEIGHT * POINTS)
    normals = np.dstack([-across / point, -down / point, np.ones_like(depth)])
    normals /= np.linalg.norm(normals, axis=2, keepdims=True)
    light = np.clip(0.25 + 0.75 * (normals @ np.array([-0.45, -0.60, 0.66])), 0, 1)
    shade = per_pixel(np.where(part, light, 0).astype(np.float32))
    cover = per_pixel(part.astype(np.float32))
    body = color("#173aa6") * 0.55 + color("#5f8dff") * (shade[..., None] * 0.80)

    picture = mix(paper(), body, 0.86 * cover)
    picture = mix(picture, color("#bcd2ff"), hidden_edges(files + ".edges") * 0.20 * cover)
    picture = mix(picture, color("#eaf1ff"), np.clip(lines, 0, 1) * 0.92)
    return mix(picture, color("#ffe27a"), np.clip(outline, 0, 1) * 0.95)


def with_notes(picture, notes, font_file):
    """Writes sizes beside the part, each with an arrow that points to the first end of its line."""
    if not notes:
        return picture
    k = 2 * SCALE
    layer = Image.new("RGBA", (WIDTH * 2, HEIGHT * 2), (190, 212, 255, 0))
    draw = ImageDraw.Draw(layer)
    ink = (205, 222, 255, 235)
    font = ImageFont.truetype(font_file, int(10.5 * k))
    for note in notes:
        x1, y1, x2, y2 = (number * k for number in note["line"])
        draw.line([x1, y1, x2, y2], fill=ink, width=int(0.8 * k))
        angle = math.atan2(y1 - y2, x1 - x2)
        c, s = math.cos(angle), math.sin(angle)
        draw.polygon([(x1, y1), (x1 - 7 * k * c + 2 * k * s, y1 - 7 * k * s - 2 * k * c),
                      (x1 - 7 * k * c - 2 * k * s, y1 - 7 * k * s + 2 * k * c)], fill=ink)
        draw.text([number * k for number in note["at"]], note["text"], font=font, fill=ink,
                  anchor="mm" if note.get("middle") else "rm")
    alpha = np.asarray(layer.resize((WIDTH, HEIGHT), Image.LANCZOS), np.float32)[..., 3] / 255
    return mix(picture, color("#cddeff"), alpha)


def joined(left, right, seam):
    """Both pictures with the glowing seam between them."""
    way = X - (seam * SCALE + (Y - HEIGHT / 2) * LEAN)
    picture = mix(left, right, np.clip(way / 1.2 + 0.5, 0, 1))
    far = np.abs(way) / math.sqrt(1 + LEAN * LEAN) / SCALE
    glow = 0.42 * np.exp(-far / 5) + 0.30 * np.exp(-far / 18)
    picture = 1 - (1 - np.clip(picture, 0, 1)) * (1 - color("#ffb936") * glow[..., None])
    picture = mix(picture, color("#fff3c8"), np.clip(1.5 - far, 0, 1))
    return Image.fromarray((np.clip(picture, 0, 1) * 255).astype(np.uint8)).convert("RGBA")


# The logo

def drawn(svg, width, height):
    png = cairosvg.svg2png(bytestring=svg.encode(), output_width=int(width), output_height=int(height))
    return Image.open(io.BytesIO(png)).convert("RGBA")


def svg_of(body, box, more=""):
    gold = make_logo.gradient("gold", make_logo.GOLD, 0, 100)
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="{box}">'
            f"<defs>{gold}{make_logo.CUBE_GOLD}{more}</defs>{body}</svg>")


def put(picture, image, x, y, shadow=True):
    layer = Image.new("RGBA", picture.size)
    layer.paste(image, (int(x * SCALE), int(y * SCALE)))
    if shadow:
        alpha = layer.split()[3].filter(ImageFilter.GaussianBlur(7 * SCALE)).point(lambda p: int(p * 0.45))
        below = Image.new("RGBA", picture.size, (6, 14, 60, 0))
        below.putalpha(alpha)
        moved = np.roll(np.asarray(below), int(3 * SCALE), 0)
        picture = Image.alpha_composite(picture, Image.fromarray(moved))
    return Image.alpha_composite(picture, layer)


def with_own_logo(picture, program):
    """The logo of Spark Designer or Spark Vault, from make_logo.py."""
    vault = program == "vault"
    name, letters = make_logo.vault_name() if vault else make_logo.name()
    if vault:
        door = make_logo.around_middle(make_logo.GOLD).replace('"gold"', '"door"')
        symbol = svg_of(make_logo.safe().replace("#gold", "#door"), "-118 -118 236 236", door)
    else:
        symbol = svg_of(make_logo.cube(), "-430 -430 860 860")
    picture = put(picture, drawn(symbol, 150 * SCALE, 150 * SCALE), 27, 34 if vault else 40)
    tall = make_logo.LINE + 106
    width = (212 if vault else 252) * SCALE
    words = drawn(svg_of(name, f"-3 -3 {letters + 6} {tall}"), width, width * tall / (letters + 6))
    return put(picture, words, 34, 200 if vault else 206)


def with_logo_files(picture, logo, folder):
    """Two SVG files: a symbol, which fills a square, and the name below it."""
    symbol = (folder / logo["symbol"]).read_text(encoding="utf-8")
    picture = put(picture, drawn(symbol, 150 * SCALE, 150 * SCALE), 27, 40)
    png = cairosvg.svg2png(bytestring=(folder / logo["name"]).read_bytes(),
                           output_width=int(logo.get("width", 252) * SCALE))
    return put(picture, Image.open(io.BytesIO(png)).convert("RGBA"), 34, 206)


def with_spark(picture, seam, height):
    rays = make_logo.rays((0, 0), [255, 95, 150, 95] * 4, 40)
    spark = drawn(svg_of(make_logo.filled(rays, "#ffffff"), "-260 -260 520 520"), 84 * SCALE, 84 * SCALE)
    middle = seam + (height - HEIGHT / SCALE / 2) * LEAN
    return put(picture, spark, middle - 42, height - 42, shadow=False)


def make(program, name, wanted, folder, font):
    with tempfile.TemporaryDirectory() as scratch:
        settings = wanted.get("render", {})
        files = render(program, wanted.get("part", name), settings, scratch)
        real = np.fromfile(files + ".rgba", np.uint8).reshape(HEIGHT, WIDTH, 4)[:, :, :3].astype(np.float32) / 255
        left = drawing(files, settings.get("distance", 500), settings.get("view_angle", 20))
    left = with_notes(left, wanted.get("notes"), font)
    picture = joined(left, real, wanted["seam"])
    logo = wanted["logo"]
    picture = with_logo_files(picture, logo, folder) if isinstance(logo, dict) else with_own_logo(picture, logo)
    return with_spark(picture, wanted["seam"], wanted.get("spark", 70)).convert("RGB")


def main():
    arguments = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    arguments.add_argument("program", type=Path, help="spark3d_startup_part")
    arguments.add_argument("output", type=Path, help="folder for the JPG files")
    arguments.add_argument("names", nargs="*", help="pictures to make")
    arguments.add_argument("--pictures", type=Path, default=HERE / "pictures.json", help="another list of pictures")
    arguments.add_argument("--font", default="Inter-Medium.otf", help="font file for the sizes beside the part")
    given = arguments.parse_args()
    pictures = json.loads(given.pictures.read_text(encoding="utf-8"))
    unknown = set(given.names) - set(pictures)
    if unknown:
        arguments.error(f"{given.pictures.name} has no {', '.join(sorted(unknown))}")
    given.output.mkdir(parents=True, exist_ok=True)
    for name in given.names or pictures:
        picture = make(given.program.resolve(), name, pictures[name], given.pictures.resolve().parent, given.font)
        picture.save(given.output / f"{name}.jpg", quality=93, subsampling=0, optimize=True)
        print(name, flush=True)


if __name__ == "__main__":
    main()
