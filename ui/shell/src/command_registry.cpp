#include "spark3d/ui/shell/command_registry.hpp"

#include <cmath>
#include <numbers>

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

bool OnExtrudable(SelectionContext s, WorkbenchContext) {
    return s == SelectionContext::PlanarFace || s == SelectionContext::SketchProfile;
}

bool OnSketchProfile(SelectionContext s, WorkbenchContext) {
    return s == SelectionContext::SketchProfile;
}

bool OnSolidBody(SelectionContext s, WorkbenchContext) {
    return s == SelectionContext::SolidBody;
}

bool InSketchOnly(SelectionContext, WorkbenchContext w) {
    return w == WorkbenchContext::ActiveSketch;
}

} // namespace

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
        {"file.new", "New", "document-new", "Ctrl+N", false, false, AlwaysTrue},
        {"file.open", "Open", "document-open", "Ctrl+O", false, false, AlwaysTrue},
        {"file.save", "Save", "document-save", "Ctrl+S", false, false, AlwaysTrue},
        {"edit.undo", "Undo", "edit-undo", "Ctrl+Z", false, false, AlwaysTrue},
        {"edit.redo", "Redo", "edit-redo", "Ctrl+Y", false, false, AlwaysTrue},
        {"ui.toggle_mode", "Desktop / Tablet", "view-refresh", "Ctrl+Tab", false, false, AlwaysTrue},

        // Viewport navigation
        {"view.fit_all", "Fit All", "zoom-fit-best", "F6", false, false, AlwaysTrue},
        {"view.iso", "Isometric", "view-isometric", "Home", false, false, AlwaysTrue},

        // Context-sensitive modeling actions (queried by both Marking Menu & Shapr3D floating menu)
        {"model.extrude", "Extrude", "extrude", "E", false, false, OnExtrudable},
        {"model.revolve", "Revolve", "revolve", "R", false, false, OnSketchProfile},
        {"model.offset_face", "Offset Face", "offset", "O", false, false, OnAnyFace},
        {"model.shell", "Shell", "shell", "Shift+S", false, false, OnPlanarFace},
        {"sketch.on_face", "Sketch on Face", "sketch", "S", false, false, OnPlanarFace},
        {"model.fillet", "Fillet", "fillet", "F", false, false, OnEdge},
        {"model.chamfer", "Chamfer", "chamfer", "Shift+C", false, false, OnEdge},
        {"model.hole", "Hole Wizard", "hole", "H", false, false, OnPlanarFace},
        {"model.delete_heal", "Delete/Heal", "edit-delete", "Delete", false, true, OnAnyFace},
        {"model.move_body", "Move", "transform-move", "M", false, false, OnSolidBody},

        // Active Sketch tools
        {"sketch.line", "Line", "draw-line", "L", true, false, InSketchOnly},
        {"sketch.circle", "Circle", "draw-circle", "C", true, false, InSketchOnly},
        {"sketch.rect", "Rectangle", "draw-rectangle", "Shift+R", true, false, InSketchOnly},
        {"sketch.project", "Project Geometry", "project", "P", true, false, InSketchOnly},
        {"sketch.dimension", "Dimension", "dimension", "D", true, false, InSketchOnly},
        {"sketch.finish", "Finish Sketch", "dialog-ok-apply", "Esc", true, false, InSketchOnly},

        // Assembly actions
        {"asm.place", "Place Component", "list-add", "Ctrl+Shift+P", false, false,
         [](SelectionContext, WorkbenchContext w) { return w == WorkbenchContext::Assembly; }},
        {"asm.joint", "Joint", "joint", "J", false, false,
         [](SelectionContext, WorkbenchContext w) { return w == WorkbenchContext::Assembly; }},
        {"asm.align", "Align", "align", "A", false, false,
         [](SelectionContext s, WorkbenchContext w) {
             return w == WorkbenchContext::Assembly || s == SelectionContext::PlanarFace;
         }},
    };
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
            "ui.toggle_mode",  // NW
        };
    }
    if (selection == SelectionContext::Edge) {
        return {
            "model.fillet",    // N
            "model.chamfer",   // NE
            "view.fit_all",    // E
            "edit.redo",       // SE
            "view.iso",        // S
            "edit.undo",       // SW
            "model.extrude",   // W
            "ui.toggle_mode",  // NW
        };
    }
    if (selection == SelectionContext::PlanarFace || selection == SelectionContext::CylindricalFace) {
        return {
            "model.extrude",     // N
            "model.offset_face", // NE
            "sketch.on_face",    // E
            "model.shell",       // SE
            "model.hole",        // S
            "model.delete_heal", // SW
            "edit.undo",         // W
            "view.fit_all",      // NW
        };
    }
    return {
        "model.extrude",  // N
        "sketch.on_face", // NE
        "view.fit_all",   // E
        "edit.redo",      // SE
        "view.iso",       // S
        "edit.undo",      // SW
        "model.fillet",   // W
        "ui.toggle_mode", // NW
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
