// Shows a view that was shared from SPARK3D: the model, its parts and the comments. The picture is in scene.js.
// Everything that people wrote goes into the page as plain text, never as HTML.
"use strict";

const here = location.pathname.replace(/\/$/, "");
let comments = [], chosen = 0, strokes = [], drawing = false, stroke = null, received = "";
let inked = ""; // The view that the strokes were drawn on, as in viewNow()

onMove = () => { // A drawing belongs to the view that it was made on.
    if (chosen) {
        chosen = 0;
        markChosen();
    }
};
afterDraw = (matrix, scale) => drawInk($("ink"), scale);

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
