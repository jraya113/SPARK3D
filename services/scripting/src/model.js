// What scripts see of the part. Every call goes to the commands of ModelApi.
(function (host, global, values) {
    "use strict";

    const call = (name, fields) => JSON.parse(host.call(name, JSON.stringify(fields === undefined ? {} : fields)));

    // Handles turn into their ID wherever one is needed.
    class Handle {
        constructor(id) { this.id = id; }
        toString() { return this.id; }
        toJSON() { return this.id; }
        measure() { return call("measure", { item: this.id }); }
        distanceTo(other) { return call("measure", { item: this.id, to: String(other) }); }
    }

    class Face extends Handle {
        constructor(data) { super(data.id); Object.assign(this, data); }
        // Where a point [x, y, z] lies in a sketch on this face, such as its center
        inSketch(point) {
            if (this.kind !== "plane") throw new Error("inSketch needs a flat face");
            return Array.from(host.inSketch(this.body, this.id, point[0], point[1], point[2]));
        }
    }
    class Edge extends Handle {
        constructor(data) { super(data.id); Object.assign(this, data); }
    }

    class Body extends Handle {
        faces(test) {
            const all = call("list_faces", { body: this.id }).map(data => new Face(data));
            return test ? all.filter(test) : all;
        }
        edges(test) {
            const all = call("list_edges", { body: this.id }).map(data => new Edge(data));
            return test ? all.filter(test) : all;
        }
        // The outer flat face at a side: "top", "bottom", "front", "back", "left" or "right".
        face(side) {
            const normals = { top: [2, 1], bottom: [2, -1], back: [1, 1], front: [1, -1], right: [0, 1], left: [0, -1] };
            if (!(side in normals)) throw new Error("There is no side called '" + side + "'");
            const [axis, sign] = normals[side];
            const flat = this.faces(f => f.kind === "plane" && f.normal[axis] * sign > 0.999);
            if (flat.length === 0) throw new Error("The body has no flat face at the " + side);
            return flat.reduce((best, f) => {
                const ahead = (f.center[axis] - best.center[axis]) * sign;
                return ahead > 1e-6 || (ahead > -1e-6 && f.area > best.area) ? f : best;
            });
        }
        get volume() { return this.measure().volume; }
        get box() { return this.measure().box; }
        get size() { return this.box.size; }
    }

    class Feature extends Handle {
        constructor(id, body) { super(id); this.body = body ? new Body(body) : null; }
        get fields() { return call("list_features").find(f => f.id === this.id); }
        get name() { return this.fields.name; }
        set(fields) { call("change_feature", Object.assign({}, fields, { feature: this.id })); return this; }
        suppress(suppressed) { call("suppress_feature", { feature: this.id, suppressed: suppressed !== false }); return this; }
        remove(withDependents) { call("remove_feature", { feature: this.id, withDependents: withDependents === true }); }
    }

    // Faces and edges know their body, so that a script does not have to name it again.
    const add = fields => {
        const all = Object.assign({}, fields);
        if (all.body === undefined) {
            const owned = [].concat(all.face || [], all.faces || [], all.edges || []).find(item => item instanceof Handle && item.body);
            if (owned) all.body = owned.body;
        }
        for (const key of ["faces", "edges", "references", "toolBodies"]) {
            if (all[key] !== undefined && !Array.isArray(all[key])) all[key] = [all[key]];
        }
        const made = call("add_feature", all);
        return new Feature(made.feature, made.body);
    };
    const make = type => fields => add(Object.assign({ type: type }, fields));
    const list = items => Array.isArray(items) ? items : [items];

    const model = {
        add: add,
        box: (dx, dy, dz, more) => add(Object.assign({ type: "Box", dx: dx, dy: dy, dz: dz }, more)),
        cylinder: (radius, height, more) => add(Object.assign({ type: "Cylinder", radius: radius, height: height }, more)),
        sphere: (radius, more) => add(Object.assign({ type: "Sphere", radius: radius }, more)),
        // On "XY", "XZ" or "YZ", on a face or on a work plane.
        sketch: (on, shapes, more, ...rest) => {
            if (rest.length > 0 || (more && more.kind !== undefined)) {
                throw new Error("Several shapes go into one list: model.sketch(on, [shape, shape], {name: ...})");
            }
            const place = on instanceof Face ? { face: on } : on instanceof Feature ? { reference: on } : { plane: on };
            return add(Object.assign({ type: "Sketch", shapes: list(shapes) }, place, more));
        },
        extrude: (sketch, distance, more) => add(Object.assign({ type: "ExtrudeSketch", sketch: sketch, distance: distance }, more)),
        revolve: (sketch, more) => add(Object.assign({ type: "RevolveSketch", sketch: sketch }, more)),
        sweep: (sketch, path, more) => add(Object.assign({ type: "SweepSketch", sketch: sketch, references: [path] }, more)),
        loft: (sketches, more) => add(Object.assign({ type: "LoftSketch", references: sketches }, more)),
        hole: (face, diameter, more) => {
            const through = !more || more.depth === undefined;
            return add(Object.assign({ type: "Hole", face: face, diameter: diameter, throughAll: through }, more));
        },
        fillet: (edges, radius, more) => add(Object.assign({ type: "Fillet", edges: list(edges), radius: radius }, more)),
        chamfer: (edges, distance, more) => add(Object.assign({ type: "Chamfer", edges: list(edges), distance: distance }, more)),
        // The wall goes inwards, so that the outside keeps its size.
        shell: (openFaces, thickness, more) => add(Object.assign({ type: "Shell", faces: list(openFaces), thickness: "-(" + thickness + ")" }, more)),
        mirror: make("Mirror"),
        pattern: make("PatternRectangular"),
        patternAround: make("PatternCircular"),
        workPlane: make("WorkPlane"),
        combine: (body, others, operation) => add({ type: "CombineBodies", body: body, toolBodies: list(others), operation: operation || "Fuse" }),

        bodies: () => call("list_bodies").map(b => new Body(b.id)),
        body: name => {
            const found = call("list_bodies").find(b => b.id === String(name) || b.name === String(name));
            if (found) return new Body(found.id);
            return model.feature(String(name)).body;
        },
        features: () => call("list_features").map(f => new Feature(f.id, f.makes || f.body)),
        feature: name => {
            const f = call("list_features").find(item => item.id === String(name) || item.name === String(name));
            if (!f) throw new Error("There is no feature called '" + name + "'");
            return new Feature(f.id, f.makes || f.body);
        },
        // The names of all kinds, or what some kinds take: featureTypes("Hole", "Fillet")
        featureTypes: (...types) => call("list_feature_types", types.length > 0 ? { types: types } : {}),

        // The value of a parameter, and setting one or several.
        parameter: name => {
            const p = call("list_parameters").find(item => item.name.toLowerCase() === String(name).toLowerCase());
            if (!p) throw new Error("There is no parameter called '" + name + "'");
            return p.value;
        },
        parameters: () => call("list_parameters"),
        setParameter: (name, value) => { call("set_parameters", { values: { [name]: value } }); },
        setParameters: values => { call("set_parameters", { values: values }); },
        compare: (original, rebuilt) => call("compare", { original: original, rebuilt: rebuilt }),
        checkCollisions: options => call("check_collisions", options || {}),
        crossSection: (body, place) => call("cross_section", Object.assign({ body: body }, place)),
        evaluate: formula => call("evaluate", { formula: String(formula) }),

        configurations: () => call("list_configurations").rows.map(row => row.name),
        activate: name => { call("activate_configuration", { name: String(name) }); },
    };

    const show = value => typeof value === "string" ? value
        : value instanceof Handle ? value.id
        : value === undefined ? "undefined" : JSON.stringify(value);
    const print = (...values) => { host.print(values.map(show).join(" ")); };
    // The answers of the person to the questions of a plugin.
    const answer = item => {
        if (Array.isArray(item)) return Object.freeze(item.map(answer));
        if (item === null || typeof item !== "object") return item;
        if (item.body !== undefined) return new Body(item.body);
        const kind = item.face !== undefined ? "faces" : "edges";
        const id = item.face !== undefined ? item.face : item.edge;
        const found = new Body(id.split("/")[0])[kind](each => each.id === id);
        if (found.length === 0) throw new Error("'" + id + "' is no longer there");
        return found[0];
    };
    if (values) {
        const answers = JSON.parse(values);
        for (const name of Object.keys(answers)) answers[name] = answer(answers[name]);
        Object.defineProperty(global, "values", { value: Object.freeze(answers) });
    }
    Object.defineProperty(global, "model", { value: Object.freeze(model) });
    Object.defineProperty(global, "print", { value: print });
    Object.defineProperty(global, "console", { value: Object.freeze({ log: print }) });
})
