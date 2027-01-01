// Shows the vault to someone who signs in: files, parts lists, production files, comments and changes.
// Everything that people wrote goes into the page as plain text, never as HTML.
"use strict";

const $ = id => document.getElementById(id);
const kStates = ["In Work", "In Review", "Released", "Obsolete"];
const kOrderStates = ["Draft", "In Review", "Approved", "Released", "Obsolete", "Cancelled"];
const kRoles = ["Viewer", "Editor", "Approver", "Administrator"];
const kEditor = 1, kApprover = 2;
const kAsElsewhere = -2;
const kKept = "spark-vault"; // Until this tab is closed

let me = null;      // { token, user, role }
let folders = [];   // As the server sends them
let shown = 0;      // Counts the pages, so that a late answer does not replace a newer page

// --- The server ----------------------------------------------------------------------------------

class Refused extends Error {
    constructor(status, text) { super(text); this.status = status; }
}

async function send(path, options) {
    let answer;
    try {
        answer = await fetch(path, { ...options, headers: me ? { Authorization: "Bearer " + me.token } : {} });
    } catch {
        throw new Refused(0, "The server does not answer. Is it running, and are you in its network?");
    }
    if (!answer.ok) {
        const text = (await answer.json().catch(() => ({}))).error || "The server could not do this.";
        if (answer.status === 401 && me) {
            forget(text);
        }
        throw new Refused(answer.status, text);
    }
    return answer;
}
const ask = async (command, request = {}) => (await send("/vault-api/" + command, { method: "POST", body: JSON.stringify(request) })).json();

async function save(content, name) {
    const link = document.createElement("a");
    link.href = URL.createObjectURL(await (await send("/vault-content/" + content)).blob());
    link.download = name;
    link.click();
    setTimeout(() => URL.revokeObjectURL(link.href), 60000);
}

// --- Pieces of a page ----------------------------------------------------------------------------

function make(tag, fields = {}, ...inside) {
    const made = document.createElement(tag);
    for (const [name, value] of Object.entries(fields)) {
        if (name.startsWith("on")) {
            made.addEventListener(name.slice(2), value);
        } else if (value !== false && value !== undefined) {
            made.setAttribute(name, value === true ? "" : value);
        }
    }
    made.append(...inside.flat(Infinity).filter(part => part !== null && part !== undefined));
    return made;
}

const time = seconds => seconds ? new Date(seconds * 1000).toLocaleString([], { dateStyle: "medium", timeStyle: "short" }) : "";
const size = bytes => bytes < 1e6 ? Math.max(1, Math.round(bytes / 1e3)) + " KB" : (bytes / 1e6).toFixed(1) + " MB";
const versionText = (number, revision) => number ? String(number) + (revision ? ` (revision ${revision})` : "") : "";
const count = number => number < 0 ? "?" : String(number); // Nobody has counted yet
const partName = item => item.file ? item.path : "Standard part " + item.path.replace(/^library:/, "").replaceAll("/", ", ");
const fileLink = (file, text) => make("a", { href: "#/file/" + file }, text);
const state = (value, stage = "") => make("span", { class: "state " + ["work", "review", "released", "obsolete"][value] }, stage || kStates[value]);

/// A button that is off while its work runs, and says what went wrong.
function button(text, run, fields = {}) {
    const made = make("button", { type: "button", ...fields, onclick: async () => {
        made.disabled = true;
        say("");
        try {
            await run();
        } catch (problem) {
            say(problem.message, true);
        }
        made.disabled = false;
    } }, text);
    return made;
}

/// `columns` are [title, class]. The ones with the class "less" are left out on a phone.
function table(columns, lines) {
    const kind = column => column[1] ? { class: column[1] } : {};
    return make("div", { class: "scroll" }, make("table", {},
        make("thead", {}, make("tr", {}, columns.map(column => make("th", { scope: "col", ...kind(column) }, column[0])))),
        make("tbody", {}, lines.map(line => make("tr", {}, line.map((cell, at) => make("td", kind(columns[at]), cell)))))));
}
const section = (title, ...inside) => [make("h2", {}, title), ...inside];
const about = lines => make("dl", {}, lines.filter(line => line[1]).map(([name, value]) => [make("dt", {}, name), make("dd", {}, value)]));

function say(text, isError = false) {
    $("message").textContent = text;
    $("message").className = isError ? "error" : "";
    $("message").hidden = !text;
}

// --- Folders and rights --------------------------------------------------------------------------

const folderOf = id => folders.find(folder => folder.id === id);
const roleIn = id => { const role = folderOf(id)?.role ?? kAsElsewhere; return role === kAsElsewhere ? me.role : role; };
const highestRole = () => Math.max(me.role, ...folders.map(folder => folder.role));

function pathTo(id, last = null) {
    const steps = [];
    for (let folder = folderOf(id); folder; folder = folderOf(folder.parent)) {
        steps.unshift(folder);
    }
    const links = [make("a", { href: "#/folder/0" }, $("name").textContent), ...steps.map(folder => make("a", { href: "#/folder/" + folder.id }, folder.name))];
    return make("p", { class: "path" }, links.flatMap(link => [link, " / "]).slice(0, last === null ? -1 : undefined), last);
}

// --- The pages -----------------------------------------------------------------------------------

async function fileTable(files, withPath) {
    const picture = new Map(files.length ? await ask("pictures", { files: files.map(file => file.id) }) : []);
    return table([["", "picture"], ["Name", "name"], ["Part number"], ["State"], ["Revision"], ["Version", "number less"], ["Changed", "less"], ["Checked out by", "less"]],
        files.map(file => [
            picture.has(file.id) ? make("img", { src: "data:image/png;base64," + picture.get(file.id), alt: "" }) : "",
            fileLink(file.id, withPath ? file.path : file.name), file.properties["Part number"] || "", state(file.state, file.stage), file.revision,
            String(file.version), time(file.changedAt) + (file.changedBy ? ", " + file.changedBy : ""), file.checkedOutBy]));
}

async function folderPage(id) {
    const files = await ask("files-in", { folder: id });
    const inside = folders.filter(folder => folder.parent === id).sort((a, b) => a.name.localeCompare(b.name));
    return ["Files", pathTo(id), folderOf(id)?.archived ? make("p", { class: "faint" }, "This folder is in the archive, so nothing in it changes.") : null,
        inside.length ? make("ul", { class: "folders" }, inside.map(folder => make("li", {}, make("a", { href: "#/folder/" + folder.id }, folder.name)))) : null,
        files.length ? await fileTable(files, false) : make("p", { class: "faint" }, inside.length ? "No files directly in this folder." : "This folder is empty.")];
}

async function searchPage(words) {
    $("words").value = words;
    const files = await ask("search", { text: words });
    return ["Search", make("p", {}, `Found for "${words}": ${files.length}`), files.length ? await fileTable(files, true) : null];
}

async function tasksPage() {
    const what = task => [`Approve change order ${task.order}`, `Release change order ${task.order}`, `Change order ${task.order} came back`, "Approve file", "Answer comment"][task.kind];
    const tasks = await ask("tasks");
    return ["My Tasks", tasks.length ? table([["To do"], ["What", "name"], ["From"], ["Since", "less"], ["Comment", "name"]],
        tasks.map(task => [make("a", { href: task.file ? "#/file/" + task.file : "#/order/" + task.order }, what(task)), task.name, task.by, time(task.since), task.text]))
        : make("p", {}, "Nothing waits for you.")];
}

async function ordersPage() {
    const orders = await ask("orders");
    return ["Changes", orders.length ? table([["Number", "number"], ["Title", "name"], ["State"], ["Files", "number less"], ["Author", "less"], ["Last change", "less"]],
        orders.map(order => [make("a", { href: "#/order/" + order.id }, String(order.id)), make("a", { href: "#/order/" + order.id }, order.title), kOrderStates[order.state],
            String(order.files), order.author, time(order.changed)]))
        : make("p", {}, "There are no change orders yet. Spark Designer and Spark Vault make them.")];
}

/// A comment and the buttons that send it along. `moves` are [text, run with the comment, may do without one].
function decision(label, moves) {
    const words = make("textarea", { id: "reason", rows: 2, maxlength: 2000 });
    return make("div", { class: "decide" }, make("label", { for: "reason" }, label), words,
        make("div", { class: "row" }, moves.map(([text, run], at) => button(text, () => run(words.value.trim()), at === 0 ? { class: "main" } : {}))));
}

const kOrderMoves = [ // From, to, the role for it, the button
    [0, 1, kEditor, "Send to Review"], [1, 2, kApprover, "Approve"], [2, 3, kApprover, "Release"], [1, 0, kEditor, "Back to Draft"], [2, 0, kApprover, "Back to Draft"]];

async function orderPage(id) {
    const { order, files, impact, record, isIntact } = await ask("order", { order: id });
    const effect = ["In this order too", "Takes the new version", "Holds the old version: decide in Spark Designer", "Keeps the old version", "Still uses the obsolete part"];
    const move = async (to, reason) => {
        await ask("move-order", { order: id, state: to, reason });
        await show();
        say(`Change order ${id} is now: ${kOrderStates[to]}.` + (to === 3 ? " Spark Designer makes its PDF, DXF and STEP files when you open the vault there." : ""));
    };
    const moves = kOrderMoves.filter(([from, , role]) => from === order.state && highestRole() >= role).map(([, to, , text]) => [text, reason => move(to, reason)]);
    return [`Change ${id}`, make("p", { class: "path" }, make("a", { href: "#/orders" }, "Changes"), ` / ${id}`),
        make("h1", {}, order.title),
        isIntact ? null : make("p", { class: "error" }, "Warning: someone changed the record of this vault outside Spark Designer."),
        about([["State", kOrderStates[order.state]], ["Reason", order.reason], ["Author", order.author], ["Last change", time(order.changed)]]),
        moves.length ? section("Decide", decision("Comment, for the record", moves)) : null,
        section("Files", files.length ? table([["File", "name"], ["Change"], ["Released before", "less"], ["Version"], ["State"]],
            files.map(file => [fileLink(file.file, file.path), file.action === 0 ? "Release" : "Make obsolete", versionText(file.before, file.beforeRevision), versionText(file.version, file.revision), state(file.state)]))
            : make("p", {}, "No files yet.")),
        impact.length ? section("Affected assemblies", table([["Assembly", "name"], ["Version", "less"], ["Uses", "name"], ["What happens"]],
            impact.map(line => [fileLink(line.file, line.path), versionText(line.version, line.revision), line.part, effect[line.effect]]))) : null,
        record.length ? section("Record", table([["Time", "less"], ["User"], ["Action"], ["Reason", "name"]], record.map(line => [time(line.time), line.user, line.action, line.reason]))) : null];
}

// --- A file --------------------------------------------------------------------------------------

function fileMoves(file) {
    const role = roleIn(file.folder);
    const moves = [ // From, to, the role for it, the button
        [0, 1, kEditor, "Send to Review"], [1, 2, kApprover, "Approve and Release"], [1, 0, kEditor, "Send Back"]];
    if (file.checkedOutBy || folderOf(file.folder)?.archived) {
        return [];
    }
    return moves.filter(([from, , needed]) => from === file.state && role >= needed).map(([, to, , text]) => [text, async comment => {
        await ask("set-state", { files: [file.id], state: to, comment });
        await show();
        say(`${file.name} is now: ${kStates[to]}.` + (to === 2 ? " Spark Designer makes its PDF, DXF and STEP files when you open the vault there." : ""));
    }]);
}

function notesSection(file, notes) {
    const mayWrite = roleIn(file.folder) >= 0 && !folderOf(file.folder)?.archived;
    const finish = (note, done) => button(done ? "Mark as Done" : "Open Again", async () => { await ask("finish-note", { note: note.id, done }); await show(); });
    const words = make("textarea", { id: "note", rows: 3, maxlength: 4000 });
    return section("Comments",
        make("ul", { class: "notes" }, notes.map(note => make("li", {}, make("strong", {}, note.author), ` ${time(note.time)}, version ${note.version}`,
            note.doneBy ? `, done by ${note.doneBy}` : "", make("p", {}, note.text), note.marks ? make("p", { class: "faint" }, "With a drawing on the picture. Spark Designer shows it.") : null,
            mayWrite ? make("div", { class: "row" }, finish(note, !note.doneBy)) : null))),
        mayWrite ? make("div", { class: "decide" }, make("label", { for: "note" }, "New comment"), words, make("div", { class: "row" }, button("Add Comment", async () => {
            if (!words.value.trim()) {
                throw new Error("Write something first.");
            }
            await ask("add-note", { file: file.id, version: file.version, text: words.value.trim(), marks: "" });
            await show();
        }))) : null);
}

function releasesSection(releases) {
    return releases.length ? section("Production files", releases.flatMap(release => [
        make("p", {}, `Version ${versionText(release.version, release.revision)}, ${time(release.time)}`),
        release.problem ? make("p", { class: "error" }, release.problem) : null,
        make("div", { class: "row" }, release.files.map(file => button(`${file.name} (${size(file.size)})`, () => save(file.content, file.name))))])) : null;
}

/// The parts of an assembly at all levels, each below the one that holds it.
async function partsSection(file) {
    const { items, links } = await ask("parts-list", { file: file.id });
    if (!links.length) {
        return null;
    }
    const lines = [];
    const kMost = 5000; // A part that is used in many places has a line in each.
    const add = (parent, level) => {
        for (const link of links.filter(other => other.parent === parent)) {
            if (lines.length >= kMost) {
                return;
            }
            const item = items[link.part];
            const name = partName(item);
            const shownName = "\u2003".repeat(level) + name.slice(name.lastIndexOf("/") + 1);
            lines.push([item.file ? fileLink(item.file, shownName) : shownName, item.properties["Part number"] || "", item.properties.Title || "", item.properties.Material || "",
                count(link.quantity), versionText(item.version, item.revision), item.file ? state(item.state) : ""]);
            add(link.part, level + 1);
        }
    };
    add(0, 0);
    return section("Parts list", table([["Part", "name"], ["Part number"], ["Title", "less"], ["Material", "less"], ["Quantity", "number"], ["Version", "less"], ["State"]], lines),
        lines.length >= kMost ? make("p", { class: "faint" }, `Only the first ${kMost} lines. Spark Designer shows all.`) : null);
}

async function filePage(id) {
    const [{ file, versions, usedIn, releases }, notes, pictures] = await Promise.all([ask("details", { file: id }), ask("notes", { files: [id] }), ask("pictures", { files: [id] })]);
    const picture = new Map(pictures).get(id);
    const moves = fileMoves(file);
    return [file.name, pathTo(file.folder, file.name), make("h1", {}, file.name),
        make("div", { class: "file" }, picture ? make("img", { src: "data:image/png;base64," + picture, alt: "Picture of the model" }) : null,
            about([["State", state(file.state, file.stage)], ["Version", versionText(file.version, file.revision)], ["Changed", time(file.changedAt) + ", " + file.changedBy],
                ["Comment", file.comment], ["Checked out by", file.checkedOutBy], ...Object.entries(file.properties)])),
        make("div", { class: "row" }, button(`Download (${size(file.size)})`, () => save(file.content, file.name))),
        moves.length ? section("Decide", decision("Comment", moves)) : null,
        releasesSection(releases), file.usesModels ? await partsSection(file) : null, notesSection(file, notes),
        usedIn.length ? section("Used in", table([["File", "name"], ["Version"], ["State"]], usedIn.map(link => [fileLink(link.file, link.path), versionText(link.version, link.revision), state(link.state)]))) : null,
        section("Versions", table([["Version", "number"], ["Revision", "less"], ["Time"], ["Author"], ["Comment", "name"]],
            versions.map(version => [String(version.number), version.revision, time(version.time), version.author, version.comment])))];
}

// --- Getting around ------------------------------------------------------------------------------

async function show() {
    if (!me) {
        return;
    }
    const mine = ++shown;
    const [, part = "folder", ...rest] = location.hash.split("/");
    const id = Number(rest[0]) || 0;
    const pages = { folder: () => folderPage(id), file: () => filePage(id), search: () => searchPage(decodeURIComponent(rest.join("/"))), tasks: tasksPage, orders: ordersPage, order: () => orderPage(id) };
    try {
        folders = await ask("folders");
        const [title, ...inside] = await (pages[part] || pages.folder)();
        if (mine === shown) {
            document.title = title + " - Spark Vault";
            $("page").replaceChildren(...inside.flat(Infinity).filter(piece => piece !== null && piece !== undefined));
        }
    } catch (problem) {
        if (mine === shown && me) {
            $("page").replaceChildren();
            say(problem.message, true);
        }
    }
    const top = { file: "folder", order: "orders", search: "" }[part] ?? part;
    for (const link of document.querySelectorAll("nav a")) {
        link.dataset.part === top ? link.setAttribute("aria-current", "page") : link.removeAttribute("aria-current");
    }
}

function enter() {
    $("signIn").hidden = !!me;
    $("top").hidden = !me;
    $("page").hidden = !me;
    if (me) {
        $("me").textContent = `${me.user}, ${kRoles[me.role]}`;
        show();
    } else {
        document.title = "Spark Vault";
        $("page").replaceChildren();
        $("user").focus();
    }
}

function forget(text = "") {
    me = null;
    ++shown;
    sessionStorage.removeItem(kKept);
    say("");
    $("problem").textContent = text;
    enter();
}

$("signIn").addEventListener("submit", async event => {
    event.preventDefault();
    $("problem").textContent = "";
    try {
        me = await ask("sign-in", { user: $("user").value.trim(), password: $("password").value });
        sessionStorage.setItem(kKept, JSON.stringify(me));
        $("password").value = "";
        enter();
    } catch (problem) {
        $("problem").textContent = problem.message;
    }
});
$("signOut").addEventListener("click", async () => {
    await ask("sign-out").catch(() => {});
    forget();
});
$("find").addEventListener("submit", event => {
    event.preventDefault();
    const words = $("words").value.trim();
    if (words) {
        location.hash = "#/search/" + encodeURIComponent(words);
    }
});
window.addEventListener("hashchange", () => {
    say("");
    if (!location.hash.startsWith("#/search/")) {
        $("words").value = "";
    }
    show().then(() => window.scrollTo(0, 0));
});

(async () => {
    try {
        const vault = await ask("about");
        $("name").textContent = $("vaultName").textContent = vault.name;
        me = JSON.parse(sessionStorage.getItem(kKept) || "null");
        enter();
    } catch (problem) {
        $("signIn").hidden = true;
        say(problem.message, true);
    }
})();
