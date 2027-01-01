// Shows a view that was shared from SPARK3D: the model, its parts and the comments.
// Everything that people wrote goes into the page as plain text, never as HTML.
"use strict";

const $ = id => document.getElementById(id);
const here = location.pathname.replace(/\/$/, "");
const add = (a, b, t = 1) => [a[0] + b[0] * t, a[1] + b[1] * t, a[2] + b[2] * t];
const minus = (a, b) => add(a, b, -1);
const dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
const cross = (a, b) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]];
const unit = a => { const l = Math.hypot(...a) || 1; return [a[0] / l, a[1] / l, a[2] / l]; };
const turned = (v, axis, angle) => { // Rodrigues' formula
    const c = Math.cos(angle), s = Math.sin(angle), k = dot(axis, v) * (1 - c), w = cross(axis, v);
    return [v[0] * c + w[0] * s + axis[0] * k, v[1] * c + w[1] * s + axis[1] * k, v[2] * c + w[2] * s + axis[2] * k];
};

let gl = null, solid = null, line = null, parts = [], box = { center: [0, 0, 0], radius: 1 };
// The camera looks from `target` + `back` * distance. `height` is what the window shows at the target.
let camera = { target: [0, 0, 0], back: [0, -1, 0], up: [0, 0, 1], height: 100, flat: false };
let start = null, planned = false;
let comments = [], chosen = 0, strokes = [], drawing = false, stroke = null, received = "";
let inked = ""; // The view that the strokes were drawn on, as in viewNow()

// --- The picture ---------------------------------------------------------------------------------

function program(vertex, fragment) {
    const made = gl.createProgram();
    for (const [type, text] of [[gl.VERTEX_SHADER, vertex], [gl.FRAGMENT_SHADER, fragment]]) {
        const shader = gl.createShader(type);
        gl.shaderSource(shader, "#version 300 es\nprecision highp float;\n" + text);
        gl.compileShader(shader);
        gl.attachShader(made, shader);
    }
    gl.linkProgram(made);
    if (!gl.getProgramParameter(made, gl.LINK_STATUS)) {
        throw new Error("The graphics of this browser cannot show the model.");
    }
    return { id: made, matrix: gl.getUniformLocation(made, "matrix"), color: gl.getUniformLocation(made, "color"), back: gl.getUniformLocation(made, "back"), up: gl.getUniformLocation(made, "up") };
}

function setUp() {
    gl = $("model").getContext("webgl2", { antialias: true, alpha: true, premultipliedAlpha: true });
    if (!gl) {
        throw new Error("This browser cannot show 3D models. Try another one, or turn on hardware acceleration.");
    }
    solid = program(`
        layout(location = 0) in vec3 place; layout(location = 1) in vec3 normal;
        uniform mat4 matrix; out vec3 n;
        void main() { n = normal; gl_Position = matrix * vec4(place, 1.0); }`, `
        in vec3 n; uniform vec3 color; uniform vec3 back; uniform vec3 up; out vec4 shown;
        void main() {
            vec3 d = normalize(n);
            if (dot(d, back) < 0.0) { d = -d; }
            float front = max(dot(d, back), 0.0);
            float light = 0.34 + 0.52 * front + 0.16 * max(dot(d, normalize(back + up)), 0.0);
            float shine = 0.18 * pow(max(dot(d, normalize(2.0 * back + up)), 0.0), 40.0);
            shown = vec4(color * light + shine, 1.0);
        }`);
    line = program(`
        layout(location = 0) in vec3 place; uniform mat4 matrix;
        void main() { gl_Position = matrix * vec4(place, 1.0); gl_Position.z -= 0.0004 * gl_Position.w; }`, `
        uniform vec3 color; out vec4 shown; void main() { shown = vec4(color, 1.0); }`);
    gl.enable(gl.DEPTH_TEST);
    gl.enable(gl.POLYGON_OFFSET_FILL);
    gl.polygonOffset(1, 1);
}

function buffer(kind, data) {
    const made = gl.createBuffer();
    gl.bindBuffer(kind, made);
    gl.bufferData(kind, data, gl.STATIC_DRAW);
    return made;
}

// The file: "S3DVIEW1", the length of the JSON as 32 bits, the JSON, and then the numbers it speaks of.
function read(file) {
    const bytes = new Uint8Array(file);
    if (new TextDecoder().decode(bytes.subarray(0, 8)) !== "S3DVIEW1") {
        throw new Error("This view cannot be read. It may come from a newer version of Spark Designer.");
    }
    const length = new DataView(file).getUint32(8, true);
    const about = JSON.parse(new TextDecoder().decode(bytes.subarray(12, 12 + length)));
    const from = 12 + length;
    for (const part of about.parts) {
        const [places, normals, triangles, edges] = part.data;
        const made = { name: part.name, colors: part.colors, shown: true, edgeCount: edges[1] / 3 };
        made.faces = gl.createVertexArray();
        gl.bindVertexArray(made.faces);
        buffer(gl.ARRAY_BUFFER, new Float32Array(file, from + places[0], places[1]));
        gl.enableVertexAttribArray(0);
        gl.vertexAttribPointer(0, 3, gl.FLOAT, false, 0, 0);
        buffer(gl.ARRAY_BUFFER, new Int8Array(file, from + normals[0], normals[1]));
        gl.enableVertexAttribArray(1);
        gl.vertexAttribPointer(1, 3, gl.BYTE, true, 4, 0);
        buffer(gl.ELEMENT_ARRAY_BUFFER, new Uint32Array(file, from + triangles[0], triangles[1]));
        made.edges = gl.createVertexArray();
        gl.bindVertexArray(made.edges);
        buffer(gl.ARRAY_BUFFER, new Float32Array(file, from + edges[0], edges[1]));
        gl.enableVertexAttribArray(0);
        gl.vertexAttribPointer(0, 3, gl.FLOAT, false, 0, 0);
        gl.bindVertexArray(null);
        parts.push(made);
    }
    box = { center: about.center, radius: about.radius || 1 };
    camera = { ...about.camera };
    start = { ...about.camera };
}

function matrix(aspect) {
    const back = camera.back, right = unit(cross(camera.up, back)), up = cross(back, right);
    const half = camera.height / 2;
    const away = half / Math.tan(15 * Math.PI / 180); // A lens of 30 degrees
    const middle = dot(minus(box.center, camera.target), back), reach = box.radius * 1.05 + half * 0.01;
    const eye = camera.flat ? 0 : away;
    // Distances in front of the camera, measured from the target for a flat view
    let close = eye - middle - reach, last = eye - middle + reach;
    if (!camera.flat) {
        last = Math.max(last, away * 0.02);
        close = Math.max(close, last / 5000);
    }
    const at = add(camera.target, back, eye);
    const rows = [right, up, back].map(v => [v[0], v[1], v[2], -dot(v, at)]);
    const x = camera.flat ? 1 / (half * aspect) : away / (half * aspect), y = camera.flat ? 1 / half : away / half;
    const deep = last - close;
    const z = camera.flat ? [-2 / deep, -(last + close) / deep] : [-(last + close) / deep, -2 * last * close / deep];
    const m = new Float32Array(16);
    for (let i = 0; i < 4; ++i) {
        m[i * 4] = rows[0][i] * x;
        m[i * 4 + 1] = rows[1][i] * y;
        m[i * 4 + 2] = rows[2][i] * z[0] + (i === 3 ? z[1] : 0);
        m[i * 4 + 3] = camera.flat ? (i === 3 ? 1 : 0) : -rows[2][i];
    }
    return m;
}

function draw() {
    planned = false;
    const canvas = $("model"), ink = $("ink"), scale = Math.min(devicePixelRatio || 1, 2);
    const width = Math.max(1, Math.round(canvas.clientWidth * scale)), height = Math.max(1, Math.round(canvas.clientHeight * scale));
    for (const each of [canvas, ink]) {
        if (each.width !== width || each.height !== height) {
            each.width = width;
            each.height = height;
        }
    }
    gl.viewport(0, 0, width, height);
    gl.clearColor(0, 0, 0, 0);
    gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);
    const m = matrix(width / height);
    gl.useProgram(solid.id);
    gl.uniformMatrix4fv(solid.matrix, false, m);
    gl.uniform3fv(solid.back, camera.back);
    gl.uniform3fv(solid.up, camera.up);
    for (const part of parts.filter(p => p.shown)) {
        gl.bindVertexArray(part.faces);
        for (const [first, count, r, g, b] of part.colors) {
            gl.uniform3f(solid.color, r, g, b);
            gl.drawElements(gl.TRIANGLES, count, gl.UNSIGNED_INT, first * 4);
        }
    }
    gl.useProgram(line.id);
    gl.uniformMatrix4fv(line.matrix, false, m);
    gl.uniform3f(line.color, 0.1, 0.13, 0.17);
    for (const part of parts.filter(p => p.shown)) {
        gl.bindVertexArray(part.edges);
        gl.drawArrays(gl.LINES, 0, part.edgeCount);
    }
    drawInk(ink, scale);
}

function plan() {
    if (!planned && gl) {
        planned = true;
        requestAnimationFrame(draw);
    }
}

// --- Moving the view -----------------------------------------------------------------------------

function moved() { // A drawing belongs to the view that it was made on.
    if (chosen) {
        chosen = 0;
        markChosen();
    }
    plan();
}

function turn(dx, dy) {
    const axis = Math.abs(camera.up[2]) > 0.05 ? [0, 0, Math.sign(camera.up[2])] : camera.up;
    camera.back = turned(camera.back, axis, -dx * 0.008);
    camera.up = turned(camera.up, axis, -dx * 0.008);
    const right = unit(cross(camera.up, camera.back));
    camera.back = unit(turned(camera.back, right, -dy * 0.008));
    camera.up = unit(cross(camera.back, right));
}

function slide(dx, dy) {
    const right = unit(cross(camera.up, camera.back)), each = camera.height / $("model").clientHeight;
    camera.target = add(add(camera.target, right, -dx * each), camera.up, dy * each);
}

function zoom(factor, x, y) { // What is under the pointer stays there.
    const height = Math.min(Math.max(camera.height * factor, box.radius * 1e-4), box.radius * 200);
    const area = $("model").getBoundingClientRect(), each = (camera.height - height) / area.height;
    const right = unit(cross(camera.up, camera.back));
    camera.target = add(add(camera.target, right, (x - area.left - area.width / 2) * each), camera.up, -(y - area.top - area.height / 2) * each);
    camera.height = height;
}

function fit() {
    const area = $("model");
    camera.target = [...box.center];
    camera.height = 2.1 * box.radius * Math.max(1, area.clientHeight / area.clientWidth);
}

function look(name) {
    const sides = { front: [[0, -1, 0], [0, 0, 1]], right: [[1, 0, 0], [0, 0, 1]], top: [[0, 0, 1], [0, 1, 0]], iso: [[1, -1, 1], [-1, 1, 2]] };
    if (name === "start") {
        camera = { ...start };
    } else {
        if (sides[name]) {
            [camera.back, camera.up] = sides[name].map(unit);
        }
        fit();
    }
    moved();
}

const fingers = new Map();
function listenToCanvas(canvas) {
    canvas.addEventListener("contextmenu", event => event.preventDefault());
    canvas.addEventListener("pointerdown", event => {
        canvas.setPointerCapture(event.pointerId);
        fingers.set(event.pointerId, [event.clientX, event.clientY]);
        $("hint").hidden = true;
    });
    canvas.addEventListener("pointermove", event => {
        const last = fingers.get(event.pointerId);
        if (!last) {
            return;
        }
        const now = [event.clientX, event.clientY], dx = now[0] - last[0], dy = now[1] - last[1];
        if (fingers.size === 2) {
            const other = [...fingers].find(([id]) => id !== event.pointerId)[1];
            slide(dx / 2, dy / 2);
            zoom(Math.hypot(last[0] - other[0], last[1] - other[1]) / Math.max(1, Math.hypot(now[0] - other[0], now[1] - other[1])),
                 (now[0] + other[0]) / 2, (now[1] + other[1]) / 2);
        } else if (event.buttons & 6 || event.shiftKey) {
            slide(dx, dy);
        } else {
            turn(dx, dy);
        }
        fingers.set(event.pointerId, now);
        if (dx || dy) {
            moved();
        }
    });
    for (const end of ["pointerup", "pointercancel"]) {
        canvas.addEventListener(end, event => fingers.delete(event.pointerId));
    }
    canvas.addEventListener("wheel", event => {
        event.preventDefault();
        zoom(Math.exp(Math.max(-1, Math.min(1, event.deltaY * (event.deltaMode ? 0.05 : 0.0015)))), event.clientX, event.clientY);
        moved();
    }, { passive: false });
    canvas.addEventListener("keydown", event => {
        const keys = { ArrowLeft: [-20, 0], ArrowRight: [20, 0], ArrowUp: [0, -20], ArrowDown: [0, 20] };
        const area = canvas.getBoundingClientRect(), x = area.left + area.width / 2, y = area.top + area.height / 2;
        if (keys[event.key]) {
            turn(...keys[event.key]);
        } else if (event.key === "+" || event.key === "-") {
            zoom(event.key === "+" ? 0.85 : 1.18, x, y);
        } else {
            return;
        }
        event.preventDefault();
        moved();
    });
}

// --- Drawing on the view -------------------------------------------------------------------------
// Points are measured from the middle of the window, in heights of the window, so that they fit any other window.

const viewNow = () => JSON.stringify({ camera, hidden: parts.map((part, i) => part.shown ? -1 : i).filter(i => i >= 0) });

function shownStrokes() {
    const comment = comments.find(c => c.id === chosen);
    return comment ? comment.look.strokes : strokes.length && viewNow() === inked ? strokes : [];
}

function drawInk(canvas, scale) {
    const pen = canvas.getContext("2d");
    pen.clearRect(0, 0, canvas.width, canvas.height);
    pen.lineJoin = pen.lineCap = "round";
    for (const [color, width] of [["#ffffff", 6], ["#d3261b", 3]]) {
        pen.strokeStyle = color;
        pen.lineWidth = width * scale;
        for (const points of shownStrokes()) {
            pen.beginPath();
            for (let i = 0; i + 1 < points.length; i += 2) {
                pen.lineTo(canvas.width / 2 + points[i] * canvas.height, canvas.height / 2 + points[i + 1] * canvas.height);
            }
            pen.stroke();
        }
    }
}

function setDrawing(on) {
    drawing = on;
    $("stage").classList.toggle("drawing", on);
    $("draw").setAttribute("aria-pressed", String(on));
    $("undo").hidden = strokes.length === 0;
    plan();
}

function listenToInk(ink) {
    const point = event => {
        const area = ink.getBoundingClientRect();
        return [(event.clientX - area.left - area.width / 2) / area.height, (event.clientY - area.top - area.height / 2) / area.height].map(v => Math.round(v * 1e4) / 1e4);
    };
    ink.addEventListener("pointerdown", event => {
        ink.setPointerCapture(event.pointerId);
        if (!strokes.length) {
            inked = viewNow();
        }
        stroke = [...point(event), ...point(event)];
        strokes.push(stroke);
        plan();
    });
    ink.addEventListener("pointermove", event => {
        if (stroke) {
            const [x, y] = point(event), end = stroke.length;
            if (Math.hypot(x - stroke[end - 2], y - stroke[end - 1]) > 0.004) {
                stroke.push(x, y);
                plan();
            }
        }
    });
    for (const end of ["pointerup", "pointercancel"]) {
        ink.addEventListener(end, () => {
            stroke = null;
            setDrawing(drawing);
        });
    }
}

// --- Parts ---------------------------------------------------------------------------------------

function listParts() {
    $("partList").replaceChildren(...parts.map(part => {
        const item = document.createElement("li"), label = document.createElement("label"), box = document.createElement("input");
        box.type = "checkbox";
        box.checked = part.shown;
        box.addEventListener("change", () => {
            part.shown = box.checked;
            moved();
        });
        label.append(box, part.name);
        item.append(label);
        return item;
    }));
}

function showOnly(hidden) {
    parts.forEach((part, i) => { part.shown = !hidden.includes(i); });
    listParts();
}

// --- Comments ------------------------------------------------------------------------------------

/// What another person sent. Nothing of it is trusted to be complete or right.
function lookOf(mark) {
    const look = { camera: null, hidden: [], strokes: [] };
    const isNumber = v => typeof v === "number" && Number.isFinite(v);
    try {
        const sent = JSON.parse(mark);
        const eye = sent.camera;
        if (eye && [eye.target, eye.back, eye.up].every(v => Array.isArray(v) && v.length === 3 && v.every(isNumber)) && eye.height > 0 && isNumber(eye.height)) {
            look.camera = { target: eye.target, back: unit(eye.back), up: unit(eye.up), height: eye.height, flat: eye.flat === true };
        }
        if (Array.isArray(sent.hidden)) {
            look.hidden = sent.hidden.filter(isNumber);
        }
        if (Array.isArray(sent.strokes)) {
            look.strokes = sent.strokes.filter(points => Array.isArray(points) && points.every(isNumber));
        }
    } catch {
        // A comment without a view of its own
    }
    return look;
}

function markChosen() {
    for (const button of $("commentList").querySelectorAll("button")) {
        button.setAttribute("aria-pressed", String(Number(button.dataset.id) === chosen));
    }
}

function choose(comment) {
    setDrawing(false);
    if (comment.look.camera) {
        camera = { ...comment.look.camera };
        showOnly(comment.look.hidden);
    }
    chosen = comment.id;
    markChosen();
    plan();
}

function showComments(answer) {
    if (received === JSON.stringify(answer)) {
        return;
    }
    received = JSON.stringify(answer);
    document.title = answer.name + " - Spark Designer";
    $("title").textContent = answer.name;
    $("author").textContent = `Shared by ${answer.author}, ${new Date(answer.time * 1000).toLocaleDateString()}`;
    comments = answer.comments.map(comment => ({ ...comment, look: lookOf(comment.mark) }));
    $("noComments").hidden = comments.length > 0;
    $("showComments").textContent = comments.length ? `Comments (${comments.length})` : "Comments";
    $("commentList").replaceChildren(...comments.map(comment => {
        const item = document.createElement("li"), button = document.createElement("button");
        const name = document.createElement("strong"), time = document.createElement("time"), text = document.createElement("p");
        button.type = "button";
        button.dataset.id = comment.id;
        name.textContent = comment.name;
        time.textContent = new Date(comment.time * 1000).toLocaleString([], { dateStyle: "medium", timeStyle: "short" });
        text.textContent = comment.text || "(a drawing)";
        button.append(name, time, text);
        button.addEventListener("click", () => choose(comment));
        item.append(button);
        return item;
    }));
    markChosen();
    plan();
}

async function ask(what, options) {
    let answer;
    try {
        answer = await fetch(here + what, options);
    } catch {
        throw new Error("The server does not answer.");
    }
    if (!answer.ok) {
        const reason = await answer.json().catch(() => ({}));
        throw new Error(reason.error || "The server does not answer.");
    }
    return answer;
}

async function readComments() {
    try {
        showComments(await (await ask("/comments")).json());
    } catch {
        // The next try may work.
    }
}

async function send(event) {
    event.preventDefault();
    const name = $("name").value.trim(), text = $("text").value.trim();
    $("problem").textContent = "";
    if (!text && !strokes.length) {
        $("problem").textContent = "Write a comment or draw on the view.";
        return;
    }
    const mark = JSON.stringify({ ...JSON.parse(strokes.length ? inked : viewNow()), strokes });
    if (mark.length > 20000) {
        $("problem").textContent = "The drawing is too large. Undo some lines.";
        return;
    }
    $("send").disabled = true;
    try {
        const answer = await ask("/comments", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ name, text, mark }) });
        $("text").value = "";
        strokes = [];
        setDrawing(false);
        showComments(await answer.json());
    } catch (problem) {
        $("problem").textContent = problem.message;
    }
    $("send").disabled = false;
}

function listenToButtons() {
    for (const button of $("views").querySelectorAll("button")) {
        button.addEventListener("click", () => look(button.dataset.view));
    }
    for (const [button, panel] of [["showParts", "parts"], ["showComments", "comments"]]) {
        $(button).addEventListener("click", () => {
            $(panel).hidden = !$(panel).hidden;
            $(button).setAttribute("aria-expanded", String(!$(panel).hidden));
        });
    }
    $("allParts").addEventListener("click", () => {
        showOnly([]);
        moved();
    });
    $("draw").addEventListener("click", () => {
        chosen = 0;
        markChosen();
        if (!drawing && strokes.length) { // Back to where the first lines are
            const look = JSON.parse(inked);
            camera = look.camera;
            showOnly(look.hidden);
        }
        setDrawing(!drawing);
    });
    $("undo").addEventListener("click", () => {
        strokes.pop();
        setDrawing(drawing);
    });
    $("write").addEventListener("submit", send);
}

async function run() {
    listenToButtons();
    await readComments();
    try {
        setUp();
        read(await (await ask("/model")).arrayBuffer());
    } catch (problem) {
        $("notice").textContent = problem.message;
        gl = null;
        return;
    }
    $("notice").hidden = true;
    listParts();
    listenToCanvas($("model"));
    listenToInk($("ink"));
    new ResizeObserver(plan).observe($("stage"));
    plan();
    setInterval(() => {
        if (!document.hidden && !stroke) {
            readComments();
        }
    }, 20000);
}

run();
