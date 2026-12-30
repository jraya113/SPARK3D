const { length, width, height, wall, columns, rows } = values;
const dx = (length - wall) / columns - wall;
const dy = (width - wall) / rows - wall;
if (dx <= 0 || dy <= 0 || height <= wall) throw new Error("The walls leave no room for the compartments");

const outline = model.sketch("XY", { kind: "rectangle", center: [0, 0], width: length, height: width }, { name: "Tray outline" });
const tray = model.extrude(outline, height, { name: "Tray" }).body;

const top = tray.face("top");
const [x, y] = top.inSketch(top.center);
const compartments = [];
for (let column = 0; column < columns; ++column) {
    for (let row = 0; row < rows; ++row) {
        compartments.push({
            kind: "rectangle", width: dx, height: dy,
            center: [x + (column - (columns - 1) / 2) * (dx + wall), y + (row - (rows - 1) / 2) * (dy + wall)]
        });
    }
}
const openings = model.sketch(top, compartments, { name: "Compartments" });
model.extrude(openings, height - wall, { body: tray, operation: "Cut", side: "AgainstNormal", name: "Compartments" });
print("Each compartment is", dx.toFixed(1), "x", dy.toFixed(1), "mm");
