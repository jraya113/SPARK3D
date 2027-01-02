// A model with its annotations in one file, for people without Spark Designer. The picture is in scene.js.
// PAGE has the texts and views, MODEL the triangles, and LINES the corners of what is written on the model.

const INK = [0.05, 0.17, 0.42], MARKED_INK = [0.80, 0.25, 0.02], MARKED_FACE = [1.0, 0.72, 0.30];
let inkLines = null, view = -1, marked = -1, isShown = true;
let found = null; // The annotations on the face that was clicked

const inView = i => view < 0 || PAGE.views[view].annotations.includes(i);
const bytesOf = text => Uint8Array.from(atob(text), c => c.charCodeAt(0)).buffer;

function element(kind, text) {
    const made = document.createElement(kind);
    made.textContent = text;
    return made;
}

// --- What is written on the model ----------------------------------------------------------------

/// Letters are drawn as their outlines filled: each triangle to the first corner turns the marks of the pixels around, and
/// the pixels that were turned an odd number of times are inside.
function drawFilled(outlines, color) {
    gl.enable(gl.STENCIL_TEST);
    gl.colorMask(false, false, false, false);
    gl.depthMask(false);
    gl.stencilFunc(gl.ALWAYS, 0, 1);
    gl.stencilOp(gl.KEEP, gl.KEEP, gl.INVERT);
    const fill = () => outlines.forEach(([first, count]) => gl.drawArrays(gl.TRIANGLE_FAN, first, count));
    fill();
    gl.colorMask(true, true, true, true);
    gl.stencilFunc(gl.EQUAL, 1, 1);
    gl.stencilOp(gl.KEEP, gl.KEEP, gl.ZERO);
    gl.uniform3fv(line.color, color);
    fill();
    gl.depthMask(true);
    gl.disable(gl.STENCIL_TEST);
}

function drawMarkedFaces(matrix) {
    gl.useProgram(solid.id);
    gl.uniform3fv(solid.color, MARKED_FACE);
    gl.depthFunc(gl.LEQUAL);
    for (const [part, face] of PAGE.annotations[marked].faces) {
        if (parts[part].shown) {
            gl.bindVertexArray(parts[part].faces);
            for (const [, first, count] of parts[part].ranges.filter(range => range[0] === face)) {
                gl.drawElements(gl.TRIANGLES, count, gl.UNSIGNED_INT, first * 4);
            }
        }
    }
    gl.depthFunc(gl.LESS);
}

afterDraw = matrix => {
    if (marked >= 0) {
        drawMarkedFaces(matrix);
    }
    gl.useProgram(line.id);
    gl.uniformMatrix4fv(line.matrix, false, matrix);
    gl.uniform4fv(line.cut, NO_CUT); // A cut leaves the annotations whole.
    gl.bindVertexArray(inkLines);
    PAGE.annotations.forEach((annotation, i) => {
        if (i !== marked && !(isShown && inView(i))) {
            return;
        }
        const color = i === marked ? MARKED_INK : INK;
        gl.uniform3fv(line.color, color);
        for (const [first, count] of annotation.lines) {
            gl.drawArrays(gl.LINE_STRIP, first, count);
        }
        drawFilled(annotation.fills, color);
    });
    gl.bindVertexArray(null);
};

function loadLines() {
    const corners = new Float32Array(bytesOf(LINES));
    inkLines = gl.createVertexArray();
    gl.bindVertexArray(inkLines);
    buffer(gl.ARRAY_BUFFER, corners);
    gl.enableVertexAttribArray(0);
    gl.vertexAttribPointer(0, 3, gl.FLOAT, false, 0, 0);
    gl.bindVertexArray(null);
    for (let i = 0; i < corners.length; i += 3) { // All of them have to lie in front of the camera.
        box.radius = Math.max(box.radius, Math.hypot(corners[i] - box.center[0], corners[i + 1] - box.center[1], corners[i + 2] - box.center[2]));
    }
}

// --- Choosing ------------------------------------------------------------------------------------

function mark(i) {
    marked = marked === i ? -1 : i;
    listAnnotations();
    plan();
}

function listAnnotations() {
    const shown = PAGE.annotations.map((annotation, i) => i).filter(i => found ? found.includes(i) : inView(i));
    $("chosenFace").hidden = !found;
    $("noAnnotations").hidden = shown.length > 0;
    $("annotationTitle").textContent = `Annotations (${shown.length})`;
    $("annotationList").replaceChildren(...shown.map(i => {
        const item = document.createElement("li"), button = element("button", PAGE.annotations[i].text);
        button.type = "button";
        button.setAttribute("aria-pressed", String(i === marked));
        button.addEventListener("click", () => mark(i));
        item.append(button);
        return item;
    }));
}

function showView(i) {
    view = i;
    found = null;
    marked = -1;
    cut = i < 0 ? null : PAGE.views[i].cut;
    camera = { ...(i < 0 ? start : PAGE.views[i].camera) };
    [...$("viewList").querySelectorAll("button")].forEach((button, n) => button.setAttribute("aria-pressed", String(n - 1 === i)));
    listAnnotations();
    plan();
}

function listViews() {
    $("viewBlock").hidden = PAGE.views.length === 0;
    $("viewList").replaceChildren(...[{ name: "Everything" }, ...PAGE.views].map((each, n) => {
        const item = document.createElement("li"), button = element("button", each.name);
        button.type = "button";
        button.addEventListener("click", () => showView(n - 1));
        item.append(button);
        return item;
    }));
}

/// Where the line of sight through a point of the window first meets a part: the part and its face.
function faceAt(x, y) {
    const area = $("model").getBoundingClientRect(), each = camera.height / area.height;
    const right = unit(cross(camera.up, camera.back));
    const on = add(add(camera.target, right, (x - area.left - area.width / 2) * each), camera.up, -(y - area.top - area.height / 2) * each);
    const eye = add(camera.target, camera.back, camera.flat ? 0 : camera.height / 2 / Math.tan(15 * Math.PI / 180));
    const way = camera.flat ? minus([0, 0, 0], camera.back) : unit(minus(on, eye)), from = camera.flat ? add(on, camera.back, box.radius * 4) : eye;
    let best = Infinity, hit = null;
    parts.forEach((part, number) => {
        const corner = i => [part.places[i * 3], part.places[i * 3 + 1], part.places[i * 3 + 2]];
        for (let t = 0; part.shown && t < part.triangles.length; t += 3) {
            const a = corner(part.triangles[t]), u = minus(corner(part.triangles[t + 1]), a), v = minus(corner(part.triangles[t + 2]), a);
            const p = cross(way, v), d = dot(u, p), s = minus(from, a), m = dot(s, p) / d, q = cross(s, u), n = dot(way, q) / d, far = dot(v, q) / d;
            if (Math.abs(d) > 1e-12 && m >= 0 && n >= 0 && m + n <= 1 && far > 0 && far < best) {
                const place = add(from, way, far);
                if (!cut || dot(place, cut) <= cut[3]) {
                    best = far;
                    hit = [number, t];
                }
            }
        }
    });
    if (!hit) {
        return null;
    }
    const range = parts[hit[0]].ranges.find(([, first, count]) => hit[1] >= first && hit[1] < first + count);
    return range ? [hit[0], range[0]] : null;
}

function chooseFace(x, y) {
    const face = faceAt(x, y);
    const on = face ? PAGE.annotations.map((a, i) => i).filter(i => PAGE.annotations[i].faces.some(([p, f]) => p === face[0] && f === face[1])) : [];
    found = on.length ? on : null;
    marked = on.length ? on[0] : -1;
    listAnnotations();
    plan();
}

// --- The page ------------------------------------------------------------------------------------

function listAbout() {
    const revision = PAGE.about.find(([name]) => name === "Revision");
    $("revision").textContent = revision ? `Revision ${revision[1]}` : "";
    $("about").replaceChildren(...PAGE.about.map(([name, text]) => {
        const row = document.createElement("tr"), head = element("th", name);
        head.scope = "row";
        row.append(head, element("td", text));
        return row;
    }));
    $("notesBlock").hidden = !PAGE.notes;
    $("notes").textContent = PAGE.notes;
}

function listBodies() {
    $("partsBlock").hidden = parts.length < 2;
    $("partList").replaceChildren(...parts.map(part => {
        const item = document.createElement("li"), label = document.createElement("label"), check = document.createElement("input");
        check.type = "checkbox";
        check.checked = true;
        check.addEventListener("change", () => {
            part.shown = check.checked;
            plan();
        });
        label.append(check, part.name);
        item.append(label);
        return item;
    }));
}

function listen() {
    for (const button of $("views").querySelectorAll("[data-view]")) {
        button.addEventListener("click", () => look(button.dataset.view));
    }
    $("showAnnotations").addEventListener("click", () => {
        isShown = !isShown;
        $("showAnnotations").setAttribute("aria-pressed", String(isShown));
        plan();
    });
    $("showPanel").addEventListener("click", () => {
        $("panel").hidden = !$("panel").hidden;
        $("showPanel").setAttribute("aria-expanded", String(!$("panel").hidden));
    });
    $("allAgain").addEventListener("click", () => {
        found = null;
        marked = -1;
        listAnnotations();
        plan();
    });
    let down = null;
    $("model").addEventListener("pointerdown", event => { down = event.button === 0 ? [event.clientX, event.clientY] : null; });
    $("model").addEventListener("pointerup", event => { // A drag turns the view and chooses nothing.
        if (down && Math.hypot(event.clientX - down[0], event.clientY - down[1]) < 4) {
            chooseFace(event.clientX, event.clientY);
        }
        down = null;
    });
}

function run() {
    listAbout();
    listViews();
    listAnnotations();
    try {
        setUp();
        read(bytesOf(MODEL));
        loadLines();
    } catch (problem) {
        $("notice").textContent = problem.message;
        gl = null;
        return;
    }
    $("notice").hidden = true;
    listBodies();
    listen();
    listenToCanvas($("model"));
    new ResizeObserver(plan).observe($("stage"));
    showView(PAGE.views.length ? 0 : -1);
}

run();
