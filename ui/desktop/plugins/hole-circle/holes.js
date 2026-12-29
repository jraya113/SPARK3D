// `values` has the answers from the panel, under the names in plugin.json.
const { face, count, circle, hole, through, depth } = values;
if (face.kind !== "plane") throw new Error("Select a flat face");
if (count > 1 && circle * Math.sin(Math.PI / count) <= hole) throw new Error("The holes overlap. Take fewer or smaller ones, or a larger circle");

const [x, y] = face.inSketch(face.center);
const points = [];
for (let i = 0; i < count; ++i) {
    const angle = 2 * Math.PI * i / count;
    points.push({ kind: "point", at: [x + circle / 2 * Math.cos(angle), y + circle / 2 * Math.sin(angle)] });
}
const places = model.sketch(face, points, { name: "Hole circle" });
model.add(Object.assign({ type: "Hole", face: face, sketch: places, diameter: hole, throughAll: through }, through ? {} : { depth: depth }));
