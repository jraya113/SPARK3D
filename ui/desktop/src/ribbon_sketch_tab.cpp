#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "ribbon_builder.hpp"
#include "spark3d/ui/help/help_popup.hpp"
#include "theme.hpp"

#include <QAction>
#include <QLabel>
#include <QTabBar>
#include <QTabWidget>
#include <QToolButton>

namespace spark3d::ui::desktop {

void DesktopWorkspace::BuildSketchTab() {
    struct Tool {
        const char* command;
        QString text;
        const char* icon;
        QString tip;
    };
    // Every button is named after its command and is switched on by EnterSketchMode.
    const auto item = [this](const Tool& tool) {
        const QString command = QString::fromLatin1(tool.command);
        return RibbonItem{command, tool.text, QString::fromLatin1(tool.icon),
                          [this, command]() { ExecuteRegistryCommand(command); }, tool.tip};
    };
    const auto prepare = [this](QToolButton* button, const Tool& tool) {
        button->setProperty("command", QString::fromLatin1(tool.command));
        button->setCheckable(true);
        button->setEnabled(false);
        button->setProperty(help::kHelpNote, tr("You can use this while a sketch is open."));
        sketchButtons_.push_back(button);
    };
    const auto large = [&](const Tool& tool) -> QWidget* {
        auto* button = MakeLargeButton(this, item(tool));
        prepare(button, tool);
        return button;
    };
    // One button for all kinds of a shape, as in Inventor.
    const auto list = [&](const QString& text, const std::vector<Tool>& tools) -> QWidget* {
        std::vector<RibbonItem> items;
        for (const auto& tool : tools) {
            items.push_back(tool.command ? item(tool) : RibbonItem{{}, tool.text, {}, {}, {}});
        }
        auto* button = new DropButton(this, text, items);
        prepare(button, tools.front());
        return button;
    };
    const auto small = [&](const std::vector<Tool>& tools, bool iconsOnly = false) {
        std::vector<RibbonItem> items;
        for (const auto& tool : tools) {
            items.push_back(item(tool));
        }
        auto* column = MakeSmallButtons(this, items, iconsOnly);
        for (const auto& tool : tools) {
            prepare(column->findChild<QToolButton*>(QString::fromLatin1(tool.command)), tool);
        }
        return column;
    };

    auto* start = MakeLargeButton(this, {QStringLiteral("sketchTabStartButton"), tr("Start 2D\nSketch"),
                                         QStringLiteral("sketch"),
                                         [this]() { ExecuteRegistryCommand(QStringLiteral("sketch.on_face")); },
                                         tr("Select a flat face or a plane first, or click one afterwards"), QStringLiteral("sketch.on_face")});
    modelControls_.push_back(start);

    const QString onSelection = tr("Select what this applies to first, then click here.");
    sketchTabIndex_ = ribbon_->addTab(
        MakeRibbonTab(
            ribbon_,
            {{tr("Sketch"), {start}},
             {tr("Create"),
              {list(tr("Line"),
                    {{"sketch.line", tr("Line"), "line", tr("Click the start, then every next corner. Drag from an end for an arc")},
                     {"sketch.spline", tr("Spline"), "spline", tr("Click points, and double-click the last one")},
                     {"sketch.spline_control", tr("Control Point Spline"), "spline-control", tr("Click points that pull the curve towards them, and double-click the last one")},
                     {"sketch.equation", tr("Equation Curve"), "equation-curve", tr("Draws a curve from formulas for x and y")}}),
               list(tr("Circle"),
                    {{"sketch.circle", tr("Center Point Circle"), "circle", tr("Click the center, then the edge")},
                     {"sketch.circle_two_point", tr("Two Point Circle"), "circle-two-point", tr("Click two points across from each other")},
                     {"sketch.circle_three_point", tr("Three Point Circle"), "circle-three-point", tr("Click three points on the circle")},
                     {"sketch.circle_tangent", tr("Tangent Circle"), "circle-tangent", tr("Click three lines that it touches")},
                     {"sketch.ellipse", tr("Ellipse"), "ellipse", tr("Click the center, the end of one axis, then the other width")}}),
               list(tr("Arc"),
                    {{"sketch.arc3", tr("Three Point Arc"), "arc-3-point", tr("Click the start, the end, and a point between them")},
                     {"sketch.arc_tangent", tr("Tangent Arc"), "arc-tangent", tr("Click the end of a line or an arc, then where the new arc ends")},
                     {"sketch.arc", tr("Center Point Arc"), "arc", tr("Click the center, the start and the end")}}),
               list(tr("Rectangle"),
                    {{"sketch.rect", tr("Two Point Rectangle"), "rectangle", tr("Click two opposite corners")},
                     {"sketch.rect_three_point", tr("Three Point Rectangle"), "rectangle-three-point", tr("Click both ends of a side, then the opposite side")},
                     {"sketch.rect_center", tr("Two Point Center Rectangle"), "rectangle-center", tr("Click the center, then a corner")},
                     {"sketch.rect_center_three_point", tr("Three Point Center Rectangle"), "rectangle-center-three-point", tr("Click the center, the middle of a side, then the side next to it")},
                     {nullptr, tr("Slot"), nullptr, {}},
                     {"sketch.slot", tr("Center to Center Slot"), "slot", tr("Click the centers of both ends, then the side")},
                     {"sketch.slot_overall", tr("Overall Slot"), "slot-overall", tr("Click both ends, then the side")},
                     {"sketch.slot_center", tr("Center Point Slot"), "slot-center", tr("Click the middle, the center of one end, then the side")},
                     {"sketch.slot_arc_three_point", tr("Three Point Arc Slot"), "slot-arc-three-point", tr("Click the centers of both ends, a point on the arc, then the side")},
                     {"sketch.slot_arc_center", tr("Center Point Arc Slot"), "slot-arc-center", tr("Click the center of the arc, the centers of both ends, then the side")},
                     {nullptr, tr("Polygon"), nullptr, {}},
                     {"sketch.polygon", tr("Polygon"), "polygon", tr("Click the center, then a corner or a side")}}),
               small({{"sketch.fillet", tr("Fillet"), "sketch-fillet", tr("Rounds corners where two lines meet")},
                      {"sketch.chamfer", tr("Chamfer"), "sketch-chamfer", tr("Cuts corners where two lines meet")},
                      {"sketch.offset", tr("Offset"), "offset", onSelection}}),
               small({{"sketch.text", tr("Text"), "sketch-text", tr("Click where the text starts")},
                      {"sketch.point", tr("Point"), "sketch-point", tr("Marks places, for example for holes")},
                      {"sketch.snaps", tr("Snaps"), "sketch-snaps", tr("Chooses what clicks snap to: corners, midpoints, centers and more")}}),
               large({"sketch.project", tr("Project\nGeom"), "project-edge", tr("Click a face to use all of its edges, or click single edges, axes, planes or points, also in the model browser")})}},
             {tr("Modify"),
              {small({{"sketch.trim", tr("Trim"), "trim", tr("Click the piece to remove")},
                      {"sketch.extend", tr("Extend"), "extend", tr("Click near the end to lengthen")},
                      {"sketch.split", tr("Split"), "split", tr("Click where to split")}}),
               small({{"sketch.move", tr("Move / Copy"), "move", onSelection},
                      {"sketch.rotate", tr("Rotate / Scale"), "rotate", onSelection},
                      {"sketch.stretch", tr("Stretch"), "sketch-stretch", tr("Moves what is selected, and the lines to the rest follow")}})}},
             {tr("Pattern"),
              {small({{"sketch.pattern_rect", tr("Rectangular"), "sketch-pattern-rect", onSelection},
                      {"sketch.pattern_circ", tr("Circular"), "sketch-pattern-circ", onSelection},
                      {"sketch.mirror", tr("Mirror"), "sketch-mirror",
                       tr("Select what to mirror, and the mirror line last")}})}},
             {tr("Constrain"),
              {list(tr("Dimension"),
                    {{"sketch.dimension", tr("Dimension"), "dimension", tr("Click what to measure, then where the size goes, and type it")},
                     {"sketch.auto_dimension", tr("Auto Dimension"), "sketch-auto-dimension", tr("Adds the constraints and sizes that are still missing")}}),
               small({{"sketch.coincident", tr("Coincident"), "coincident", tr("Click two points, or a point and a curve")},
                      {"sketch.fix", tr("Fix"), "fix-point", tr("Click what has to stay where it is")},
                      {"sketch.horiz", tr("Horizontal"), "horizontal", tr("Click a line, or two points")}}, true),
               small({{"sketch.collinear", tr("Collinear"), "collinear", tr("Click two lines that lie on one line")},
                      {"sketch.parallel", tr("Parallel"), "parallel", tr("Click two lines")},
                      {"sketch.vert", tr("Vertical"), "vertical", tr("Click a line, or two points")}}, true),
               small({{"sketch.concentric", tr("Concentric"), "concentric", tr("Click two circles or arcs")},
                      {"sketch.perp", tr("Perpendicular"), "perpendicular", tr("Click two lines")},
                      {"sketch.tangent", tr("Tangent"), "tangent", tr("Click a circle or an arc, and what it touches")}}, true),
               small({{"sketch.symmetric", tr("Symmetric"), "symmetric", tr("Click two points or lines, then the line between them")},
                      {"sketch.equal", tr("Equal"), "equal", tr("Click two lines, or two circles or arcs")},
                      {"sketch.midpoint", tr("Midpoint"), "sketch-midpoint", tr("Click a point, then the line that has it in the middle")}}, true),
               small({{"sketch.check_profile", tr("Check Profile"), "check-profile", tr("Finds gaps, open ends and crossings in the outline, and closes gaps")},
                      {"sketch.fix_conflict", tr("Fix Conflict"), "fix-conflict", tr("Shows constraints that contradict each other, and lets you choose what gives way")}}, true)}},
             {tr("Insert"),
              {small({{"sketch.insert_picture", tr("Picture"), "insert-picture", tr("Puts a photo or a scan under the sketch, to trace it")},
                      {"sketch.insert_drawing", tr("Drawing"), "insert-drawing", tr("Adds the lines and curves of a DXF, SVG or PDF file")},
                      {"sketch.insert_points", tr("Points"), "insert-points", tr("Adds points from an Excel or CSV file")}}),
               small({{"sketch.mesh_section", tr("Mesh Section"), "mesh-section", tr("Draws where the sketch cuts a mesh, as lines and arcs")}})}},
             {tr("Format"),
              {small({{"sketch.construction", tr("Construction"), "construction-line",
                       tr("Turns the selection into construction lines, or draws new ones that way")},
                      {"sketch.centerline", tr("Centerline"), "centerline",
                       tr("Turns the selected lines into centerlines, or draws new ones that way")},
                      {"sketch.driven", tr("Driven"), "driven-dimension",
                       tr("Makes the selected dimensions only show a size, or adds new ones that way")}})}},
             {tr("Show"),
              {small({{"sketch.slice", tr("Slice"), "sketch-slice", tr("Leaves out what lies in front of the sketch")},
                      {"sketch.keep_relations", tr("Keep Relations"), "keep-relations", tr("Keeps lines level, parallel and tangent while you drag, also without constraints")},
                      {"sketch.open_ends", tr("Open Ends"), "open-ends", tr("Marks where the outline is not closed")}}, true),
               small({{"sketch.show_constraints", tr("Show Constraints"), "constraints-show", tr("Shows the signs of constraints")},
                      {"sketch.hide_constraints", tr("Hide Constraints"), "constraints-hide", tr("Hides the signs of constraints")}}, true)}},
             {tr("Exit"),
              {large({"sketch.finish", tr("Finish\nSketch"), "finish-sketch", tr("Keeps the sketch and returns to the tab you came from")}),
               large({"sketch.cancel", tr("Cancel\nSketch"), "cancel-sketch", tr("Closes the sketch without its changes")})},
              true}}),
        tr("Sketch"));
}

void DesktopWorkspace::EnterSketchMode() {
    inSketch_ = true;
    tabBeforeSketch_ = ribbon_->currentIndex() == sketchTabIndex_ ? 0 : ribbon_->currentIndex();
    lastCommand_.clear();
    for (int i = 0; i < ribbon_->count(); ++i) {
        // A command of the model finishes the sketch first. The other pages would hide it.
        ribbon_->setTabEnabled(i, tabUses_[static_cast<std::size_t>(i)] != TabUse::Environment && i != pdmTabIndex_);
    }
    ribbon_->setTabVisible(sketchTabIndex_, true);
    ribbon_->setCurrentIndex(sketchTabIndex_);
    ribbon_->tabBar()->setTabTextColor(sketchTabIndex_, CurrentTheme().sketchTab);
    for (auto* action : sketchShortcuts_) {
        action->setEnabled(true);
    }
    for (auto* action : modelShortcuts_) {
        action->setEnabled(action->objectName().startsWith(QLatin1String("view.")));
    }
    for (auto* button : sketchButtons_) {
        button->setEnabled(true);
    }
    for (auto* control : modelControls_) {
        control->setEnabled(false);
    }
    ShowSketchCanvas(true);
    UpdateSketchButtons();
    ClearError();
    UpdateDocumentTitle();
    emit StatusMessage(tr("Sketch started. Pick a tool, or project edges of the model."));
}

void DesktopWorkspace::ExitSketchMode() {
    inSketch_ = false;
    lastCommand_.clear();
    for (int i = 0; i < ribbon_->count(); ++i) {
        ribbon_->setTabEnabled(i, true);
    }
    ribbon_->tabBar()->setTabTextColor(sketchTabIndex_, QColor());
    const TabUse open = tabUses_[static_cast<std::size_t>(ribbon_->currentIndex())];
    if (open == TabUse::Sketch || open == TabUse::Always || open == TabUse::Tools) {
        GoToTab(tabBeforeSketch_); // From any other tab, a command has finished the sketch and goes on there.
    }
    ShowUsableTabs();
    for (auto* action : sketchShortcuts_) {
        action->setEnabled(false);
    }
    for (auto* action : modelShortcuts_) {
        action->setEnabled(true);
    }
    UpdateSketchButtons();
    for (auto* button : sketchButtons_) {
        button->setEnabled(false);
    }
    for (auto* control : modelControls_) {
        control->setEnabled(true);
    }
    ShowSketchCanvas(false);
    dofStatusLabel_->clear();
    emit SketchStateChanged();
}

} // namespace spark3d::ui::desktop
