#!/usr/bin/env python3
"""Makes the lists of ready motors and rocket parts in ui/desktop/data.

The lists come from two open collections, which are not part of this repository:

  git clone https://github.com/openrocket/motor-database
  git clone https://github.com/openrocket/openrocket-database
  python scripts/make_rocket_data.py motor-database openrocket-database

Only motor files that ThrustCurve.org marks as public domain are used. Comments are left out,
because they name the people who sent the files in.
"""
import argparse
import csv
import json
import pathlib
import re
import xml.etree.ElementTree as ET

OUT = pathlib.Path(__file__).resolve().parent.parent / "ui" / "desktop" / "data"
MILLIMETERS = {"m": 1000.0, "cm": 10.0, "mm": 1.0, "in": 25.4, "ft": 304.8, "mil": 0.0254}
GRAMS = {"kg": 1000.0, "g": 1.0, "oz": 28.349523125, "lb": 453.59237}
# To kg/m3, kg/m2 and kg/m
DENSITY = {"kg/m3": 1.0, "g/cm3": 1000.0, "lb/ft3": 16.018463, "oz/in3": 1729.994, "lb/in3": 27679.9}
SURFACE = {"kg/m2": 1.0, "g/m2": 0.001, "g/cm2": 10.0, "oz/in2": 43.9418, "oz/ft2": 0.305152, "lb/ft2": 4.88243}
LINE = {"kg/m": 1.0, "g/m": 0.001, "oz/ft": 0.0930102, "lb/ft": 1.48816}
SHAPES = {"CONICAL": 0, "OGIVE": 1, "ELLIPSOID": 2, "POWER": 3, "PARABOLIC": 4, "HAACK": 5}
# A certification test counts more than the maker's file, and that more than a user's.
SOURCES = {"cert": 0, "mfr": 1, "user": 2}


def text_of(value):
    """A number without needless digits."""
    return f"{value:.4g}" if abs(value) < 1000 else f"{value:.6g}"


def read_rasp(text):
    lines = [l.split(";")[0].strip() for l in text.splitlines()]
    lines = [l for l in lines if l]
    head = lines[0].split()
    points = []
    for line in lines[1:]:
        words = line.split()
        if len(words) != 2:
            break
        points.append((float(words[0]), float(words[1])))
    return head[1:6], points


def read_rocksim(text):
    engine = ET.fromstring(text.encode()).find(".//engine")
    get = engine.get
    head = [get("dia"), get("len"), get("delays", "").replace(",", "-").replace(" ", "") or "P",
            text_of(float(get("propWt")) / 1000), text_of(float(get("initWt")) / 1000)]
    return head, [(float(p.get("t")), float(p.get("f"))) for p in engine.iter("eng-data")]


def make_motors(repository):
    base = repository / "data" / "thrustcurve.org"
    motors = json.loads((base / "motors_metadata.json").read_text())["motors"]
    files = {p.stem.rsplit("_", 1)[1]: p for p in base.glob("*/*_*.r*")}
    best = {}
    for key, info in json.loads((base / "simfile_to_motor.json").read_text()).items():
        if info["license"] != "PD" or key not in files or info["motorId"] not in motors:
            continue
        rank = (SOURCES[info["source"]], info["format"] != "RASP", key)
        best[info["motorId"]] = min(best.get(info["motorId"], (rank, info["format"])), (rank, info["format"]))
    entries, skipped = [], []
    for motor_id, (rank, form) in best.items():
        motor = motors[motor_id]
        name = f'{motor["manufacturer"]} {motor["designation"]}'
        try:
            head, points = (read_rasp if form == "RASP" else read_rocksim)(
                files[rank[2]].read_text(encoding="utf-8", errors="replace"))
            thrust = [p[1] for p in points]
            if len(points) < 3 or max(thrust) <= 0:
                raise ValueError("no thrust curve")
            if not 0 < float(head[3]) < float(head[4]):
                raise ValueError("weights")
            impulse = sum((b[0] - a[0]) * (a[1] + b[1]) / 2 for a, b in zip([(0, 0), *points], points))
            if not 300 < impulse / float(head[3]) < 2700:
                raise ValueError("more or less thrust than its propellant can give")
        except (ValueError, TypeError, AttributeError, IndexError, ET.ParseError) as problem:
            skipped.append(f"{name}: {problem}")
            continue
        designation = re.sub(r"[\s;]+", "_", motor["designation"])
        lines = [f'{designation} {" ".join(head)} {motor["manufacturer"]}']
        lines += [f"  {text_of(t)} {text_of(f)}" for t, f in points]
        if points[-1][1] > 0:
            lines.append(f"  {text_of(points[-1][0] + 0.001)} 0")
        entries.append(((motor["manufacturer"], float(head[0]), motor["totImpulseNs"], designation), lines))
    entries.sort(key=lambda e: e[0])
    out = ["; Motor data that ThrustCurve.org marks as public domain.",
           "; Made by scripts/make_rocket_data.py. Do not edit by hand."]
    for _, lines in entries:
        out += [";"] + lines
    (OUT / "motors.eng").write_text("\n".join(out) + "\n", encoding="utf-8", newline="\n")
    print(len(entries), "motors;", len(skipped), "left out:", *skipped, sep="\n  ")


def value(element, tag, units):
    found = element.find(tag)
    if found is None or not (found.text or "").strip():
        return 0.0
    return float(found.text) * units[found.get("Unit", "").replace("^", "")]


def make_parts(repository):
    rows, skipped, seen = [], [], set()
    kinds = {"NoseCone": "nose", "BodyTube": "tube", "Transition": "transition", "LaunchLug": "lug",
             "Parachute": "parachute"}
    paths = sorted((p for p in (repository / "orc").iterdir() if p.suffix.lower() == ".orc"),
                   key=lambda p: p.name.lower())
    trees = [ET.parse(p).getroot() for p in paths]

    def densities(tree):
        out = {}
        for m in tree.iter("Material"):
            if m.find("Density") is not None:
                kind = m.findtext("Type").strip().upper()
                scale = {"BULK": DENSITY, "SURFACE": SURFACE, "LINE": LINE}[kind]
                unit = m.find("Density").get("Unit", "").replace("^", "") or next(iter(scale))
                out[(kind, m.findtext("Name").strip())] = float(m.findtext("Density")) * scale[unit]
        return out

    common = {}
    for tree in trees:
        common.update({k: v for k, v in densities(tree).items() if k not in common})
    for tree in trees:
        known = {**common, **densities(tree)}

        def density(element, tag="Material"):
            m = element.find(tag)
            return known[(m.get("Type", "BULK").upper(), m.text.strip())]

        for e in tree.find("Components"):
            kind = kinds.get(e.tag)
            if not kind:
                continue
            words = [re.sub(r"\s+", " ", (e.findtext(t) or "")).strip()
                     for t in ("Manufacturer", "PartNumber", "Description")]
            try:
                mm = lambda tag: value(e, tag, MILLIMETERS)
                row = dict.fromkeys(("shape", "length", "fore", "aft", "wall", "foreShoulder", "aftShoulder",
                                     "foreShoulderDiameter", "aftShoulderDiameter", "density", "mass"), 0.0)
                row["mass"] = value(e, "Mass", GRAMS)
                if kind == "parachute":
                    row["fore"] = mm("Diameter")
                    if not row["mass"]:
                        row["mass"] = 1000 * density(e) * 3.141592653589793 / 4 * (row["fore"] / 1000) ** 2
                        if e.find("LineMaterial") is not None:
                            row["mass"] += (1000 * density(e, "LineMaterial") * float(e.findtext("LineCount") or 0)
                                            * mm("LineLength") / 1000)
                    row["aft"] = float(e.findtext("DragCoefficient") or 0)
                else:
                    row["density"] = density(e)
                    row["length"] = mm("Length")
                    filled = (e.findtext("Filled") or "").strip().lower() == "true"
                    if kind in ("tube", "lug"):
                        row["fore"] = row["aft"] = mm("OutsideDiameter")
                        inner = mm("InsideDiameter")
                        row["wall"] = (row["fore"] - inner) / 2 if inner else mm("Thickness")
                        if not 0 < row["wall"] < row["fore"] / 2:
                            raise ValueError("wall")
                    else:
                        row["shape"] = SHAPES[e.findtext("Shape").strip().upper()]
                        row["wall"] = 0.0 if filled else mm("Thickness")
                        if kind == "nose":
                            row["aft"] = mm("OutsideDiameter")
                            row["aftShoulder"], row["aftShoulderDiameter"] = mm("ShoulderLength"), mm("ShoulderDiameter")
                        else:
                            row["fore"], row["aft"] = mm("ForeOutsideDiameter"), mm("AftOutsideDiameter")
                            for side in ("Fore", "Aft"):
                                low = side.lower()
                                row[low + "Shoulder"] = mm(side + "ShoulderLength")
                                row[low + "ShoulderDiameter"] = mm(side + "ShoulderDiameter")
                        if not (filled or row["wall"] or row["mass"]):
                            raise ValueError("neither wall nor weight")
                        for side in ("fore", "aft"):
                            if row[side + "Shoulder"] and not 0 < row[side + "ShoulderDiameter"] < row[side]:
                                raise ValueError("shoulder")
                    if row["length"] <= 0 or row["aft"] <= 0 or row["density"] <= 0:
                        raise ValueError("size")
                    if kind == "tube" and row["density"] > 3000:
                        raise ValueError("a density that no tube has")
                if kind == "parachute" and (row["fore"] <= 0 or row["mass"] <= 0):
                    raise ValueError("size")
            except (KeyError, ValueError, AttributeError) as problem:
                skipped.append(f"{e.tag} {words[0]} {words[1]}: {problem!r}")
                continue
            line = [kind, *words, *(text_of(v) if v else "0" for v in row.values())]
            if tuple(line) not in seen:
                seen.add(tuple(line))
                rows.append(line)
    order = list(kinds.values())
    rows.sort(key=lambda r: (order.index(r[0]), r[1].lower(), float(r[6] or 0) or float(r[7]), float(r[5]), r[2]))
    with open(OUT / "rocket_parts.csv", "w", encoding="utf-8", newline="") as file:
        writer = csv.writer(file, lineterminator="\n")
        writer.writerow(["kind", "maker", "number", "description", *row.keys()])
        writer.writerows(rows)
    print(len(rows), "parts;", len(skipped), "left out:", *skipped, sep="\n  ")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("motors", type=pathlib.Path)
    parser.add_argument("parts", type=pathlib.Path)
    arguments = parser.parse_args()
    OUT.mkdir(parents=True, exist_ok=True)
    make_motors(arguments.motors)
    make_parts(arguments.parts)
