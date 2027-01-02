#include "spark3d/ui/shell/command_registry.hpp"

#include "spark3d/ui/shell/program_setup.hpp"

#include <cmath>
#include <numbers>
#include <utility>

namespace spark3d::ui::shell {

namespace {

bool AlwaysTrue(SelectionContext, WorkbenchContext) { return true; }

bool OnPlanarFace(SelectionContext s, WorkbenchContext) {
    return s == SelectionContext::PlanarFace;
}

bool OnAnyFace(SelectionContext s, WorkbenchContext) {
    return s == SelectionContext::PlanarFace || s == SelectionContext::CylindricalFace;
}

bool OnEdge(SelectionContext s, WorkbenchContext) {
    return s == SelectionContext::Edge;
}

bool OnFaceOrEdge(SelectionContext s, WorkbenchContext w) {
    return OnAnyFace(s, w) || OnEdge(s, w);
}

bool OnExtrudable(SelectionContext s, WorkbenchContext) {
    return s == SelectionContext::PlanarFace || s == SelectionContext::SketchProfile;
}

bool OnSketchProfile(SelectionContext s, WorkbenchContext) {
    return s == SelectionContext::SketchProfile;
}

bool OnSolidBody(SelectionContext s, WorkbenchContext) {
    return s == SelectionContext::SolidBody;
}

/// Never offered for a selection. The desktop shows these commands in its ribbon and by shortcut.
bool InRibbonOnly(SelectionContext, WorkbenchContext) { return false; }

bool InSketchOnly(SelectionContext, WorkbenchContext w) {
    return w == WorkbenchContext::ActiveSketch;
}

} // namespace

std::string_view StandardKeysOf(std::string_view id) {
    if (const auto* command = CommandRegistry::Instance().FindById(id); command && !command->shortcut.empty()) {
        return command->shortcut;
    }
    static constexpr std::pair<std::string_view, std::string_view> kButtons[] = {
        {"sketch.fillet", "F"},
        {"sketch.chamfer", "CH"},
        {"sketch.extend", "EX"},
        {"sketch.move", "MO"},
        {"sketch.rotate", "RO"},
        {"sketch.pattern_rect", "RP"},
        {"sketch.pattern_circ", "CP"},
        {"sketch.mirror", "MI"},
        {"sketch.text", "T"},
        {"sketch.point", "PO"},
        {"sketch.spline", "SP"},
        {"sketch.equal", "="},
        {"sketch.horiz", "-"},
        {"sketch.vert", "I"},
        {"directEditButton", "DE"},
        {"boxButton", "BOX"},
        {"cylinderButton", "CYL"},
        {"interferenceButton", "IA"},
        {"assemblyPatternButton", "PC"},
        {"baseViewsButton", "BV"},
        {"projectedViewButton", "PV"},
        {"auxiliaryViewButton", "AV"},
        {"drawingSectionButton", "SV"},
        {"detailViewButton", "DV"},
        {"breakViewButton", "BRV"},
        {"drawingDimensionButton", "D"},
        {"drawingTextButton", "T"},
        {"leaderTextButton", "LE"},
        {"balloonButton", "B"},
        {"datumButton", "DI"},
        {"surfaceTextureButton", "ST"},
        {"geometricToleranceButton", "FC"},
        {"weldSymbolButton", "WS"},
        {"partsListButton", "PL"},
        {"holeTableButton", "HTV"},
        {"revisionTableButton", "RTB"},
        {"autoBalloonButton", "BA"},
        {"centerMarkButton", "CM"},
        {"centerLineButton", "CL"},
        {"ordinateDimensionButton", "ODS"},
        {"baselineDimensionButton", "BDA"},
        {"revisionMarkButton", "RT"},
        {"customTableButton", "TB"},
        {"newSheetButton", "Ctrl+Shift+N"},
    };
    for (const auto& [name, keys] : kButtons) {
        if (name == id) {
            return keys;
        }
    }
    return {};
}

CommandRegistry::CommandRegistry() {
    RegisterDefaults();
}

const CommandRegistry& CommandRegistry::Instance() {
    static const CommandRegistry kInstance;
    return kInstance;
}

void CommandRegistry::RegisterDefaults() {
    commands_ = {
        // File & session (QAT)
        {"file.new", "New", "new", "Ctrl+N", false, false, AlwaysTrue},
        {"file.open", "Open", "open", "Ctrl+O", false, false, AlwaysTrue},
        {"file.close", "Close", "close-document", "Ctrl+W", false, false, InRibbonOnly},
        {"file.save", "Save", "save", "Ctrl+S", false, false, AlwaysTrue},
        {"edit.undo", "Undo", "undo", "Ctrl+Z", false, false, AlwaysTrue},
        {"edit.redo", "Redo", "redo", "Ctrl+Y", false, false, AlwaysTrue},
        {"edit.find_command", "Search Commands", "search", "Ctrl+F", false, false, InRibbonOnly},
        {"ui.toggle_mode", "Desktop / Tablet", "desktop-tablet", "Ctrl+Shift+T", false, false, AlwaysTrue},
        {"help.manual", "Manual", "help", "F1", false, false, InRibbonOnly},
        {"help.about", "About " + CurrentSetup().name, "about", "", false, false, InRibbonOnly},
        {"help.updates", "Check for Updates", "check-updates", "", false, false, InRibbonOnly},
        {"help.crash_reports", "Crash Reports", "crash-reports", "", false, false, InRibbonOnly},

        // Viewport navigation
        {"view.fit_all", "Fit All", "fit", "Home", false, false, AlwaysTrue},
        {"view.iso", "Home View", "home-view", "F6", false, false, AlwaysTrue},
        {"view.previous", "Previous View", "previous-view", "F5", false, false, InRibbonOnly},
        {"view.look_at", "Look At", "look-at", "PgUp", false, false, InRibbonOnly},
        {"view.zoom_window", "Zoom Window", "zoom-window", "Z", false, false, InRibbonOnly},
        {"view.hide", "Hide", "hide", "Alt+V", false, false, InRibbonOnly},
        {"view.isolate", "Isolate", "isolate", "", false, false, InRibbonOnly},
        {"view.show_all", "Show All", "show", "", false, false, InRibbonOnly},
        {"view.part_colors", "Part Colors", "part-colors", "", false, false, InRibbonOnly},
        {"tools.section", "Half Section View", "section-view", "", false, false, InRibbonOnly},
        {"tools.quarter_section", "Quarter Section View", "section-quarter", "", false, false, InRibbonOnly},
        {"tools.three_quarter_section", "Three Quarter Section View", "section-three-quarter", "", false, false, InRibbonOnly},
        {"tools.end_section", "End Section View", "section-end", "", false, false, InRibbonOnly},
        {"view.pan", "Pan", "pan", "", false, false, InRibbonOnly},
        {"view.zoom", "Zoom", "zoom", "", false, false, InRibbonOnly},
        {"view.orbit", "Orbit", "orbit", "", false, false, InRibbonOnly},
        {"view.constrained_orbit", "Constrained Orbit", "constrained-orbit", "", false, false, InRibbonOnly},

        // Context-sensitive modeling actions (queried by both Marking Menu & Shapr3D floating menu)
        {"model.extrude", "Extrude", "extrude", "E", false, false, OnExtrudable},
        {"model.revolve", "Revolve", "revolve", "R", false, false, OnSketchProfile},
        {"model.offset_face", "Offset Face", "offset-face", "O", false, false, OnAnyFace},
        {"model.press_pull", "Press Pull", "push-pull", "Q", false, false, OnFaceOrEdge},
        {"model.shell", "Shell", "shell", "SH", false, false, OnPlanarFace},
        {"sketch.on_face", "Sketch on Face", "sketch", "S", false, false, OnPlanarFace},
        {"model.fillet", "Fillet", "fillet", "F", false, false, OnEdge},
        {"model.chamfer", "Chamfer", "chamfer", "CH", false, false, OnEdge},
        {"model.hole", "Hole Wizard", "hole", "H", false, false, OnPlanarFace},
        {"model.delete_heal", "Delete/Heal", "delete-face", "Delete", false, true, OnAnyFace},
        {"model.move_body", "Move", "move-body", "", false, false, OnSolidBody},

        // Modeling actions that the desktop offers in its ribbon
        {"model.sweep", "Sweep", "sweep", "SW", false, false, InRibbonOnly},
        {"model.loft", "Loft", "loft", "LO", false, false, InRibbonOnly},
        {"model.rib", "Rib", "rib", "", false, false, InRibbonOnly},
        {"model.coil", "Coil", "coil", "", false, false, InRibbonOnly},
        {"model.emboss", "Emboss", "emboss", "", false, false, InRibbonOnly},
        {"model.form", "Form", "form", "", false, false, InRibbonOnly},
        {"model.edit_form", "Edit Form", "edit-form", "", false, false, InRibbonOnly},
        {"model.combine", "Combine", "union", "", false, false, InRibbonOnly},
        {"model.split_body", "Split Body", "split-body", "", false, false, InRibbonOnly},
        {"model.split_face", "Split Face", "split-face", "", false, false, InRibbonOnly},
        {"model.find_features", "Find Features", "find-features", "", false, false, InRibbonOnly},
        {"model.scale_body", "Scale Body", "scale", "", false, false, InRibbonOnly},
        {"model.align", "Align", "align", "", false, false, InRibbonOnly},
        {"model.boss", "Boss", "boss", "", false, false, InRibbonOnly},
        {"model.snap_fit", "Snap Fit", "snap-fit", "", false, false, InRibbonOnly},
        {"model.lip", "Lip", "lip", "", false, false, InRibbonOnly},
        {"model.rest", "Rest", "rest", "", false, false, InRibbonOnly},
        {"model.teardrop", "Teardrop Holes", "teardrop", "", false, false, InRibbonOnly},
        {"model.lightening", "Lightening", "lightening", "", false, false, InRibbonOnly},
        {"model.knurl", "Knurl", "knurl", "", false, false, InRibbonOnly},
        {"model.edge_joint", "Edge Joint", "edge-joint", "", false, false, InRibbonOnly},
        {"model.body_joint", "Body Joint", "body-joint", "", false, false, InRibbonOnly},
        {"model.twist_lock", "Twist Lock", "twist-lock", "", false, false, InRibbonOnly},
        {"model.bolt_pocket", "Bolt Pocket", "bolt-pocket", "", false, false, InRibbonOnly},
        {"model.print_hinge", "Print Hinge", "print-hinge", "", false, false, InRibbonOnly},
        {"model.split_for_bed", "Split for Bed", "split-for-bed", "", false, false, InRibbonOnly},
        {"model.fit_coupon", "Fit Coupon", "fit-coupon", "", false, false, InRibbonOnly},
        {"model.molded_part", "Molded Part", "molded-part", "", false, false, InRibbonOnly},
        {"model.molded_element", "Molded Element", "molded-element", "", false, false, InRibbonOnly},
        {"model.composite", "Composite Layup", "composite-layup", "", false, false, InRibbonOnly},
        {"model.ply_patterns", "Ply Patterns", "ply-patterns", "", false, false, InRibbonOnly},
        {"sketch.space", "3D Sketch", "sketch-3d", "", false, false, InRibbonOnly},
        {"sketch.helix", "Helical Curve", "helix-curve", "", false, false, InRibbonOnly},
        {"sketch.project_surface", "Project to Surface", "project-surface", "", false, false, InRibbonOnly},
        {"sketch.crossing", "Intersection Curve", "intersection-curve", "", false, false, InRibbonOnly},
        {"sketch.bridge", "Bridge Curve", "bridge-curve", "", false, false, InRibbonOnly},
        {"model.plastic_rule", "Plastic Rule", "plastic-rule", "", false, false, InRibbonOnly},
        {"model.slot", "Slot", "cut-slot", "", false, false, InRibbonOnly},
        {"model.grill", "Grill", "grill", "", false, false, InRibbonOnly},
        {"model.rule_fillet", "Rule Fillet", "rule-fillet", "", false, false, InRibbonOnly},
        {"model.sculpt", "Sculpt", "sculpt", "", false, false, InRibbonOnly},
        {"model.lattice", "Lattice", "lattice", "", false, false, InRibbonOnly},
        {"model.face_pattern", "Geometric Pattern", "face-pattern", "", false, false, InRibbonOnly},
        {"model.connect_faces", "Connect Faces", "connect-faces", "", false, false, InRibbonOnly},
        {"model.copy_object", "Copy Object", "copy-object", "", false, false, InRibbonOnly},
        {"model.bend_part", "Bend Part", "bend-part", "", false, false, InRibbonOnly},
        {"model.unwrap", "Unwrap", "unwrap", "", false, false, InRibbonOnly},
        {"model.mark", "Mark", "mark", "", false, false, InRibbonOnly},
        {"model.finish", "Finish", "finish", "", false, false, InRibbonOnly},
        {"model.decal", "Decal", "decal", "", false, false, InRibbonOnly},
        {"model.pattern_path", "Pattern Along Path", "pattern-path", "", false, false, InRibbonOnly},
        {"model.pattern_sketch", "Pattern at Sketch Points", "pattern-sketch", "", false, false, InRibbonOnly},
        {"model.draft", "Draft", "draft", "D", false, false, InRibbonOnly},
        {"model.thread", "Thread", "thread", "TH", false, false, InRibbonOnly},
        {"model.work_plane", "Work Plane", "work-plane", "]", false, false, InRibbonOnly},
        {"model.work_axis", "Work Axis", "work-axis", "/", false, false, InRibbonOnly},
        {"model.work_point", "Work Point", "work-point", ".", false, false, InRibbonOnly},
        {"model.pattern_rect", "Rectangular Pattern", "pattern-rect", "RP", false, false, InRibbonOnly},
        {"model.pattern_circ", "Circular Pattern", "pattern-circ", "CP", false, false, InRibbonOnly},
        {"model.mirror", "Mirror", "mirror", "MI", false, false, InRibbonOnly},
        {"model.edit_feature", "Edit Feature", "edit-feature", "", false, false, InRibbonOnly},
        {"sheet.face", "Sheet Metal Face", "sheet-face", "FA", false, false, InRibbonOnly},
        {"sheet.flange", "Flange", "sheet-flange", "", false, false, InRibbonOnly},
        {"sheet.hem", "Hem", "sheet-hem", "HEM", false, false, InRibbonOnly},
        {"sheet.contour", "Contour Flange", "sheet-contour", "CF", false, false, InRibbonOnly},
        {"sheet.fold", "Fold", "sheet-bend", "FO", false, false, InRibbonOnly},
        {"sheet.join", "Bend", "sheet-join", "", false, false, InRibbonOnly},
        {"sheet.cut", "Sheet Metal Cut", "sheet-cut", "", false, false, InRibbonOnly},
        {"sheet.rip", "Rip", "sheet-rip", "", false, false, InRibbonOnly},
        {"sheet.corner", "Corner", "sheet-corner", "CR", false, false, InRibbonOnly},
        {"sheet.convert", "Convert to Sheet Metal", "sheet-convert", "", false, false, InRibbonOnly},
        {"sheet.unfold", "Unfold", "sheet-unfold", "", false, false, InRibbonOnly},
        {"sheet.refold", "Refold", "sheet-refold", "", false, false, InRibbonOnly},
        {"sheet.side", "Front Side", "sheet-side", "", false, false, InRibbonOnly},
        {"sheet.mark", "Forming Line", "sheet-mark", "", false, false, InRibbonOnly},
        {"sheet.punch", "Punch", "sheet-punch", "PT", false, false, InRibbonOnly},
        {"sheet.roll", "Contour Roll", "sheet-roll", "", false, false, InRibbonOnly},
        {"sheet.loft", "Lofted Flange", "sheet-loft", "", false, false, InRibbonOnly},
        {"surface.patch", "Patch", "boundary-patch", "", false, false, InRibbonOnly},
        {"surface.stitch", "Stitch", "stitch", "", false, false, InRibbonOnly},
        {"surface.thicken", "Thicken", "thicken", "", false, false, InRibbonOnly},
        {"surface.offset", "Offset Surface", "offset-surface", "", false, false, InRibbonOnly},
        {"surface.extend", "Extend Surface", "extend-surface", "", false, false, InRibbonOnly},
        {"surface.trim", "Trim Surface", "trim-surface", "", false, false, InRibbonOnly},
        {"surface.untrim", "Untrim", "untrim", "", false, false, InRibbonOnly},
        {"surface.unstitch", "Unstitch", "unstitch", "", false, false, InRibbonOnly},
        {"surface.reverse", "Reverse Normal", "reverse-normal", "", false, false, InRibbonOnly},
        {"surface.ruled", "Ruled Surface", "ruled-surface", "", false, false, InRibbonOnly},
        {"surface.replace_face", "Replace Face", "replace-face", "", false, false, InRibbonOnly},
        {"surface.blend", "Blend Surface", "blend-surface", "", false, false, InRibbonOnly},
        {"surface.match", "Match Surface", "match-surface", "", false, false, InRibbonOnly},
        {"surface.heal", "Heal Surfaces", "heal-surfaces", "", false, false, InRibbonOnly},
        {"surface.points", "Control Points", "control-points", "", false, false, InRibbonOnly},
        {"mesh.combine", "Combine Meshes", "mesh-combine", "", false, false, InRibbonOnly},
        {"mesh.cut", "Cut Mesh", "mesh-cut", "", false, false, InRibbonOnly},
        {"mesh.shell", "Shell Mesh", "mesh-shell", "", false, false, InRibbonOnly},
        {"mesh.smooth", "Smooth Mesh", "mesh-smooth", "", false, false, InRibbonOnly},
        {"mesh.remesh", "Remesh", "mesh-even", "", false, false, InRibbonOnly},
        {"mesh.reduce", "Reduce Mesh", "mesh-reduce", "", false, false, InRibbonOnly},
        {"mesh.repair", "Repair Mesh", "mesh-repair", "", false, false, InRibbonOnly},
        {"mesh.fill", "Erase and Fill", "mesh-fill", "", false, false, InRibbonOnly},
        {"mesh.bridge", "Bridge Openings", "mesh-bridge", "", false, false, InRibbonOnly},
        {"mesh.texture", "Mesh Texture", "mesh-texture", "", false, false, InRibbonOnly},
        {"mesh.from_solid", "Convert to Mesh", "solid-to-mesh", "", false, false, InRibbonOnly},
        {"tools.measure", "Measure", "measure", "M", false, false, InRibbonOnly},
        {"select.other", "Select Other", "select-other", "", false, false, InRibbonOnly},
        {"select.more", "Select More", "select-more", "", false, false, InRibbonOnly},
        {"select.bodies", "Select Bodies", "select-body", "", false, false, InRibbonOnly},

        // Generated parts
        {"design.fill_holes", "Fill Holes", "fill-holes", "", false, false, InRibbonOnly},
        {"design.bolts", "Bolted Joint", "bolted-joint", "", false, false, InRibbonOnly},
        {"design.gears", "Gears", "gear-pair", "", false, false, InRibbonOnly},
        {"design.shaft", "Shaft", "shaft", "", false, false, InRibbonOnly},
        {"design.bearing", "Bearing", "bearing", "", false, false, InRibbonOnly},
        {"design.spring", "Spring", "spring", "", false, false, InRibbonOnly},
        {"design.belt", "Belt or Chain", "belt-drive", "", false, false, InRibbonOnly},
        {"design.track", "Track", "track", "", false, false, InRibbonOnly},
        {"design.cam", "Cam", "cam", "", false, false, InRibbonOnly},
        {"design.spline", "Spline", "spline-shaft", "", false, false, InRibbonOnly},
        {"design.o_ring", "O-Ring", "o-ring", "", false, false, InRibbonOnly},
        {"design.frame", "Frame", "frame", "", false, false, InRibbonOnly},
        {"design.trim_member", "Trim Member", "trim-member", "", false, false, InRibbonOnly},
        {"design.end_cap", "End Cap", "end-cap", "", false, false, InRibbonOnly},
        {"design.gusset", "Gusset", "gusset", "", false, false, InRibbonOnly},
        {"design.pipe", "Pipe", "pipe", "", false, false, InRibbonOnly},
        {"design.harness", "Harness", "harness", "", false, false, InRibbonOnly},
        {"design.mold", "Mold", "mold", "", false, false, InRibbonOnly},
        {"design.mold_cooling", "Mold Cooling", "mold-cooling", "", false, false, InRibbonOnly},
        {"design.ejector_pins", "Ejector Pins", "ejector-pins", "", false, false, InRibbonOnly},
        {"design.mold_base", "Mold Base", "mold-base", "", false, false, InRibbonOnly},

        // Rockets
        {"rocket.nose", "Nose Cone", "nose-cone", "", false, false, InRibbonOnly},
        {"rocket.tube", "Body Tube", "body-tube", "", false, false, InRibbonOnly},
        {"rocket.transition", "Transition", "rocket-transition", "", false, false, InRibbonOnly},
        {"rocket.sides", "Side Boosters", "side-boosters", "", false, false, InRibbonOnly},
        {"rocket.fins", "Fins", "rocket-fins", "", false, false, InRibbonOnly},
        {"rocket.mount", "Motor Mount", "motor-mount", "", false, false, InRibbonOnly},
        {"rocket.lug", "Launch Lug", "launch-lug", "", false, false, InRibbonOnly},
        {"rocket.buttons", "Rail Buttons", "rail-buttons", "", false, false, InRibbonOnly},
        {"rocket.load", "Parachute or Load", "parachute", "", false, false, InRibbonOnly},
        {"rocket.flight", "Rocket Flight", "rocket-flight", "", false, false, InRibbonOnly},

        // Machines
        {"cam.mill", "Milling Setup", "mill-setup", "", false, false, InRibbonOnly},
        {"cam.sheets", "Cut Sheets", "cut-sheets", "", false, false, InRibbonOnly},
        {"cam.machine", "Machine", "cam-machine", "", false, false, InRibbonOnly},
        {"cam.tools", "Tool Table", "tool-table", "", false, false, InRibbonOnly},
        {"cam.roughing", "Roughing", "mill-roughing", "", false, false, InRibbonOnly},
        {"cam.waterline", "Waterline", "mill-waterline", "", false, false, InRibbonOnly},
        {"cam.raster", "Raster", "mill-raster", "", false, false, InRibbonOnly},
        {"cam.cutting", "Cutting Values", "cutting-values", "", false, false, InRibbonOnly},
        {"cam.simulate", "Simulate Program", "simulate-program", "", false, false, InRibbonOnly},
        {"cam.save", "Save Program", "save-program", "", false, false, InRibbonOnly},

        // Motion studies
        {"motion.study", "New Motion Study", "motion-study", "", false, false, InRibbonOnly},
        {"motion.settings", "Study Settings", "motion-settings", "", false, false, InRibbonOnly},
        {"motion.motor", "Motor", "motion-motor", "", false, false, InRibbonOnly},
        {"motion.spring", "Spring Between Parts", "motion-spring", "", false, false, InRibbonOnly},
        {"motion.force", "Moving Force", "motion-force", "", false, false, InRibbonOnly},
        {"motion.run", "Run Motion Study", "motion-run", "", false, false, InRibbonOnly},
        {"motion.keep", "Keep Position", "motion-keep", "", false, false, InRibbonOnly},
        {"motion.video", "Save Motion Video", "motion-video", "", false, false, InRibbonOnly},
        {"motion.graph", "Output Grapher", "motion-graph", "", false, false, InRibbonOnly},
        {"motion.table", "Save Motion Table", "motion-table", "", false, false, InRibbonOnly},
        {"asm.free_mode", "Free Mode", "free-mode", "", false, false, InRibbonOnly},

        // Buildings
        {"bim.new", "New Building", "building", "", false, false, InRibbonOnly},
        {"bim.open", "Open Building", "open-building", "", false, false, InRibbonOnly},
        {"bim.save", "Save Building As", "save-building", "", false, false, InRibbonOnly},
        {"bim.level", "Level", "building-level", "", false, false, InRibbonOnly},
        {"bim.wall", "Wall", "building-wall", "", false, false, InRibbonOnly},
        {"bim.opening", "Door or Window", "building-opening", "", false, false, InRibbonOnly},
        {"bim.floor", "Floor, Roof or Room", "building-floor", "", false, false, InRibbonOnly},
        {"bim.column", "Columns", "building-column", "", false, false, InRibbonOnly},
        {"bim.beam", "Beam", "building-beam", "", false, false, InRibbonOnly},
        {"bim.stair", "Stair", "building-stair", "", false, false, InRibbonOnly},
        {"bim.roof", "Sloped Roof", "building-roof", "", false, false, InRibbonOnly},
        {"bim.ramp", "Ramp", "building-ramp", "", false, false, InRibbonOnly},
        {"bim.railing", "Railing", "building-railing", "", false, false, InRibbonOnly},
        {"bim.glasswall", "Glass Wall", "building-glass-wall", "", false, false, InRibbonOnly},
        {"bim.part", "Place Part in Building", "building-place-part", "", false, false, InRibbonOnly},
        {"bim.duct", "Duct or Pipe", "building-duct", "", false, false, InRibbonOnly},
        {"bim.types", "Types of Building Parts", "building-types", "", false, false, InRibbonOnly},
        {"bim.edit", "Edit Part of Building", "building-edit", "", false, false, InRibbonOnly},
        {"bim.copy", "Copy Part of Building", "building-copy", "", false, false, InRibbonOnly},
        {"bim.delete", "Delete Part of Building", "delete", "", false, false, InRibbonOnly},
        {"bim.move", "Move or Turn Part of Building", "building-move", "", false, false, InRibbonOnly},
        {"bim.plan", "Plan View of Building", "building-plan", "", false, false, InRibbonOnly},
        {"bim.show", "Show Parts of Building", "building-show", "", false, false, InRibbonOnly},
        {"bim.frame", "Frame Check of Building", "building-frame", "", false, false, InRibbonOnly},
        {"bim.reinforcement", "Reinforcement", "building-reinforcement", "", false, false, InRibbonOnly},
        {"bim.joint", "Steel Joint of Building", "building-joint", "", false, false, InRibbonOnly},
        {"bim.equipment", "Equipment of Building", "building-equipment", "", false, false, InRibbonOnly},
        {"bim.sizes", "Duct and Pipe Sizes", "building-sizes", "", false, false, InRibbonOnly},
        {"bim.circuits", "Circuits of Building", "building-circuits", "", false, false, InRibbonOnly},
        {"bim.energy", "Energy of Building", "building-energy", "", false, false, InRibbonOnly},
        {"bim.terrain", "Terrain of Building", "building-terrain", "", false, false, InRibbonOnly},
        {"bim.propertyline", "Property Line", "building-property-line", "", false, false, InRibbonOnly},
        {"bim.location", "Location of Building", "building-location", "", false, false, InRibbonOnly},
        {"bim.drawing", "Building Drawing", "building-drawing", "", false, false, InRibbonOnly},
        {"bim.collisions", "Collisions", "building-collisions", "", false, false, InRibbonOnly},
        {"bim.links", "Linked Buildings", "building-links", "", false, false, InRibbonOnly},
        {"bim.options", "Design Options of Building", "building-options", "", false, false, InRibbonOnly},
        {"bim.compare", "Compare Buildings", "building-compare", "", false, false, InRibbonOnly},
        {"bim.team", "Work Together on Building", "building-team", "", false, false, InRibbonOnly},
        {"bim.issues", "Issues of Building", "building-issues", "", false, false, InRibbonOnly},
        {"bim.requirements", "Requirements of Building", "building-requirements", "", false, false, InRibbonOnly},
        {"bim.schedules", "Schedules", "building-schedules", "", false, false, InRibbonOnly},
        {"bim.check", "Check Building", "building-check", "", false, false, InRibbonOnly},
        {"bim.stress", "Stress in Building", "building-stress", "", false, false, InRibbonOnly},
        {"bim.open_other", "Open Building in Other Program", "part", "", false, false, InRibbonOnly},
        {"bim.open_instructor", "Open Building for Work Instructions", "presentation", "", false, false, InRibbonOnly},

        // Active Sketch tools
        {"sketch.line", "Line", "line", "L", true, false, InSketchOnly},
        {"sketch.circle", "Circle", "circle", "C", true, false, InSketchOnly},
        {"sketch.arc", "Arc", "arc", "A", true, false, InRibbonOnly},
        {"sketch.rect", "Rectangle", "rectangle", "REC", true, false, InSketchOnly},
        {"sketch.circle_two_point", "Two Point Circle", "circle-two-point", "", true, false, InRibbonOnly},
        {"sketch.circle_three_point", "Three Point Circle", "circle-three-point", "", true, false, InRibbonOnly},
        {"sketch.circle_tangent", "Tangent Circle", "circle-tangent", "TC", true, false, InRibbonOnly},
        {"sketch.ellipse", "Ellipse", "ellipse", "EL", true, false, InRibbonOnly},
        {"sketch.spline_control", "Control Point Spline", "spline-control", "", true, false, InRibbonOnly},
        {"sketch.equation", "Equation Curve", "equation-curve", "", true, false, InRibbonOnly},
        {"sketch.insert_drawing", "Insert Drawing", "insert-drawing", "", true, false, InRibbonOnly},
        {"sketch.mesh_section", "Mesh Section", "mesh-section", "", true, false, InRibbonOnly},
        {"sketch.insert_points", "Insert Points", "insert-points", "", true, false, InRibbonOnly},
        {"sketch.auto_dimension", "Auto Dimension", "sketch-auto-dimension", "", true, false, InRibbonOnly},
        {"sketch.stretch", "Stretch", "sketch-stretch", "", true, false, InRibbonOnly},
        {"sketch.insert_picture", "Insert Picture", "insert-picture", "", true, false, InRibbonOnly},
        {"sketch.slice", "Slice Graphics", "sketch-slice", "F7", true, false, InRibbonOnly},
        {"sketch.show_constraints", "Show Constraints", "constraints-show", "F8", true, false, InRibbonOnly},
        {"sketch.hide_constraints", "Hide Constraints", "constraints-hide", "F9", true, false, InRibbonOnly},
        {"sketch.keep_relations", "Keep Relations", "keep-relations", "", true, false, InRibbonOnly},
        {"sketch.snaps", "Snaps", "sketch-snaps", "", true, false, InRibbonOnly},
        {"sketch.open_ends", "Show Open Ends", "open-ends", "", true, false, InRibbonOnly},
        {"sketch.check_profile", "Check Profile", "check-profile", "", true, false, InRibbonOnly},
        {"sketch.fix_conflict", "Fix Conflict", "fix-conflict", "", true, false, InRibbonOnly},
        {"sketch.arc3", "Three Point Arc", "arc-3-point", "A3", true, false, InRibbonOnly},
        {"sketch.arc_tangent", "Tangent Arc", "arc-tangent", "", true, false, InRibbonOnly},
        {"sketch.rect_three_point", "Three Point Rectangle", "rectangle-three-point", "REC3", true, false, InRibbonOnly},
        {"sketch.rect_center", "Two Point Center Rectangle", "rectangle-center", "", true, false, InRibbonOnly},
        {"sketch.rect_center_three_point", "Three Point Center Rectangle", "rectangle-center-three-point", "", true, false, InRibbonOnly},
        {"sketch.slot", "Center to Center Slot", "slot", "", true, false, InRibbonOnly},
        {"sketch.slot_overall", "Overall Slot", "slot-overall", "", true, false, InRibbonOnly},
        {"sketch.slot_center", "Center Point Slot", "slot-center", "", true, false, InRibbonOnly},
        {"sketch.slot_arc_three_point", "Three Point Arc Slot", "slot-arc-three-point", "", true, false, InRibbonOnly},
        {"sketch.slot_arc_center", "Center Point Arc Slot", "slot-arc-center", "", true, false, InRibbonOnly},
        {"sketch.polygon", "Polygon", "polygon", "POL", true, false, InRibbonOnly},
        {"sketch.project", "Project Geometry", "project-edge", "P", true, false, InSketchOnly},
        {"sketch.dimension", "Dimension", "dimension", "D", true, false, InSketchOnly},
        {"sketch.centerline", "Centerline", "centerline", "", true, false, InRibbonOnly},
        {"sketch.driven", "Driven Dimension", "driven-dimension", "", true, false, InRibbonOnly},
        {"sketch.trim", "Trim", "trim", "TR", true, false, InRibbonOnly},
        {"sketch.offset", "Offset", "offset", "O", true, false, InRibbonOnly},
        {"sketch.finish", "Finish Sketch", "finish-sketch", "Ctrl+Return", true, false, InSketchOnly},

        // Assembly actions
        {"asm.place", "Place Component", "insert-component", "P", false, false,
         [](SelectionContext, WorkbenchContext w) { return w == WorkbenchContext::Assembly; }},
        {"model.from_drawing", "Part from Drawing", "part-from-drawing", "", false, false, InRibbonOnly},
        {"model.derive", "Derive", "derive", "", false, false, InRibbonOnly},
        {"asm.as_built_joint", "As-built Joint", "as-built-joint", "", false, false, InRibbonOnly},
        {"asm.rigid_group", "Rigid Group", "rigid-group", "", false, false, InRibbonOnly},
        {"asm.contact_set", "Contact Set", "contact-set", "", false, false, InRibbonOnly},
        {"asm.joint_origin", "Joint Origin", "joint-origin", "", false, false, InRibbonOnly},
        {"asm.copy_with_joints", "Copy with Joints", "copy-with-joints", "", false, false, InRibbonOnly},
        {"asm.suggest", "Suggest Constraints", "suggest-constraints", "", false, false, InRibbonOnly},
        {"asm.fastener_stack", "Fastener Stacks", "fastener-stack", "", false, false, InRibbonOnly},
        {"asm.create", "Create Part in Place", "create-part", "", false, false, InRibbonOnly},
        {"asm.edit_in_place", "Edit in Place", "edit-in-place", "", false, false, InRibbonOnly},
        {"asm.surroundings", "Show Assembly", "show-assembly", "", false, false, InRibbonOnly},
        {"model.make_components", "Make Components", "make-components", "", false, false, InRibbonOnly},
        {"model.save_feature", "Save Feature", "save-feature", "", false, false, InRibbonOnly},
        {"model.insert_feature", "Insert Feature", "insert-feature", "", false, false, InRibbonOnly},
        {"asm.make_part", "Make Part", "make-part", "", false, false, InRibbonOnly},
        {"asm.imate", "iMate", "imate", "", false, false, InRibbonOnly},
        {"asm.connect_imates", "Connect iMates", "imate-connect", "", false, false, InRibbonOnly},
        {"asm.adapt_size", "Adapt Size", "adapt-size", "", false, false, InRibbonOnly},
        {"asm.cut_parts", "Cut Parts", "cut-parts", "", false, false, InRibbonOnly},
        {"doc.parameters", "Parameters", "parameters", "Ctrl+P", false, false, InRibbonOnly},
        {"doc.local_update", "Local Update", "local-update", "Ctrl+U", false, false, InRibbonOnly},
        {"asm.update", "Update Parts", "update-parts", "", false, false, InRibbonOnly},
        {"asm.replace", "Replace Part", "replace-component", "Ctrl+H", false, false, InRibbonOnly},
        {"asm.open_part", "Open Part", "open-part", "", false, false, InRibbonOnly},
        {"asm.assemble", "Assemble", "assemble", "", false, false, InRibbonOnly},
        {"asm.show_relationships", "Show Relationships", "relations-show", "", false, false, InRibbonOnly},
        {"asm.pattern_follow", "Follow Pattern", "pattern-follow", "", false, false, InRibbonOnly},
        {"asm.load_parts", "Load Parts", "load-parts", "", false, false, InRibbonOnly},
        {"asm.weld", "Weld", "weld", "", false, false, InRibbonOnly},
        {"asm.weld_all", "Weld All Joints", "weld-all", "", false, false, InRibbonOnly},
        {"asm.glue_joint", "Glue Joint", "glue-joint", "", false, false, InRibbonOnly},
        {"asm.removal_path", "Removal Path", "removal-path", "", false, false, InRibbonOnly},
        {"asm.simplify", "Simplify", "simplify", "", false, false, InRibbonOnly},
        {"asm.new_view", "New Design View", "save-view", "", false, false, InRibbonOnly},
        {"asm.new_position", "New Position", "position", "", false, false, InRibbonOnly},
        {"asm.show_sick", "Show Broken Relationships", "relations-sick", "", false, false, InRibbonOnly},
        {"asm.hide_relationships", "Hide Relationships", "relations-hide", "", false, false, InRibbonOnly},
        {"view.freedom", "Degrees of Freedom", "degrees-of-freedom", "Ctrl+Shift+E", false, false, InRibbonOnly},
        {"asm.free_move", "Free Move", "free-move", "V", false, false, InRibbonOnly},
        {"asm.free_rotate", "Free Rotate", "free-rotate", "G", false, false, InRibbonOnly},
        {"asm.grid_snap", "Grid Snap", "grid-snap", "", false, false, InRibbonOnly},
        {"asm.explode", "Exploded View", "explode", "", false, false, InRibbonOnly},
        {"asm.return", "Return to Assembly", "return-to-assembly", "", false, false, InRibbonOnly},
        {"asm.joint", "Joint", "joint", "J", false, false,
         [](SelectionContext, WorkbenchContext w) { return w == WorkbenchContext::Assembly; }},
        {"asm.align", "Constrain", "constrain", "C", false, false,
         [](SelectionContext s, WorkbenchContext w) {
             return w == WorkbenchContext::Assembly || s == SelectionContext::PlanarFace;
         }},
    };
    if (!CurrentSetup().offersUpdates) {
        std::erase_if(commands_, [](const auto& command) { return command.id == "help.updates"; });
    }
}

const CommandDef* CommandRegistry::FindById(std::string_view id) const {
    for (const auto& c : commands_) {
        if (c.id == id) {
            return &c;
        }
    }
    return nullptr;
}

std::vector<const CommandDef*> CommandRegistry::GetCommandsForSelection(
    SelectionContext selection,
    WorkbenchContext workbench) const {
    std::vector<const CommandDef*> out;
    for (const auto& c : commands_) {
        if (c.isValidFor && c.isValidFor(selection, workbench)) {
            out.push_back(&c);
        }
    }
    return out;
}

std::array<std::string, 8> CommandRegistry::GetMarkingMenuSectors(
    SelectionContext selection,
    WorkbenchContext workbench) const {
    // 0=N, 1=NE, 2=E, 3=SE, 4=S, 5=SW, 6=W, 7=NW
    if (workbench == WorkbenchContext::ActiveSketch) {
        return {
            "sketch.finish",    // N
            "sketch.dimension", // NE
            "sketch.line",      // E
            "sketch.circle",    // SE
            "sketch.rect",      // S
            "sketch.project",   // SW
            "edit.undo",        // W
            "view.fit_all",     // NW
        };
    }
    if (workbench == WorkbenchContext::Assembly) {
        return {
            "asm.place",       // N
            "asm.joint",       // NE
            "asm.align",       // E
            "edit.redo",       // SE
            "view.fit_all",    // S
            "edit.undo",       // SW
            "view.iso",        // W
            "tools.measure",   // NW
        };
    }
    if (selection == SelectionContext::Edge) {
        return {
            "model.fillet",       // N
            "model.chamfer",      // NE
            "model.edit_feature", // E
            "edit.redo",          // SE
            "view.fit_all",       // S
            "edit.undo",          // SW
            "tools.measure",      // W
            "view.iso",           // NW
        };
    }
    if (selection == SelectionContext::PlanarFace || selection == SelectionContext::CylindricalFace) {
        return {
            "model.extrude",     // N
            "model.press_pull",  // NE
            "sketch.on_face",    // E
            "model.shell",       // SE
            "model.hole",        // S
            "model.delete_heal", // SW
            "edit.undo",         // W
            "view.fit_all",      // NW
        };
    }
    return {
        "sketch.on_face",   // N
        "model.extrude",    // NE
        "model.hole",       // E
        "model.fillet",     // SE
        "view.fit_all",     // S
        "edit.undo",        // SW
        "model.revolve",    // W
        "model.work_plane", // NW
    };
}

int CommandRegistry::SectorIndexForAngleDeg(double clockwiseFromNorthDeg) noexcept {
    double a = std::fmod(clockwiseFromNorthDeg, 360.0);
    if (a < 0.0) {
        a += 360.0;
    }
    // Each sector spans 45 degrees centered on 0, 45, 90, ..., 315.
    const int sector = static_cast<int>(std::floor((a + 22.5) / 45.0)) % 8;
    return sector;
}

int CommandRegistry::SectorIndexForVector(double dx, double dy) noexcept {
    if (std::abs(dx) < 1.0e-6 && std::abs(dy) < 1.0e-6) {
        return -1;
    }
    // Screen coordinates: +x right (East, 90 deg), -y up (North, 0 deg).
    const double rad = std::atan2(dx, -dy);
    const double deg = rad * (180.0 / std::numbers::pi);
    return SectorIndexForAngleDeg(deg);
}

} // namespace spark3d::ui::shell
