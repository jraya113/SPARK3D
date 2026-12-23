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
    const auto small = [&](const std::vector<Tool>& tools) {
        std::vector<RibbonItem> items;
        for (const auto& tool : tools) {
            items.push_back(item(tool));
        }
        auto* column = MakeSmallButtons(this, items);
        for (const auto& tool : tools) {
            prepare(column->findChild<QToolButton*>(QString::fromLatin1(tool.command)), tool);
        }
        return column;
    };

    auto* start = MakeLargeButton(this, {QStringLiteral("sketchTabStartButton"), tr("Start 2D\nSketch"),
                                         QStringLiteral("sketch"), 
                                         [this]() { ExecuteRegistryCommand(QStringLiteral("sketch.on_face")); },
                                         tr("Select a flat face or a plane first, or click one afterwards (S)")});
    modelControls_.push_back(start);

    const QString onSelection = tr("Select what this applies to first, then click here.");
    sketchTabIndex_ = ribbon_->addTab(
        MakeRibbonTab(
            ribbon_,
            {{tr("Sketch"), {start}},
             {tr("Create"),
              {large({"sketch.line", tr("Line"), "line", tr("Click the start, then every next corner (L)")}),
               large({"sketch.circle", tr("Circle"), "circle", tr("Click the center, then the edge (C)")}),
               large({"sketch.arc", tr("Arc"), "arc", tr("Click the center, the start and the end (A)")}),
               large({"sketch.rect", tr("Rect"), "rectangle", tr("Click two opposite corners (Shift+R)")}),
               large({"sketch.spline", tr("Spline"), "spline", tr("Click points, and double-click the last one")}),
               small({{"sketch.arc3", tr("3-Point Arc"), "arc-3-point", tr("Click the start, the end, and a point between them")},
                      {"sketch.ellipse", tr("Ellipse"), "ellipse", tr("Click the center, the end of one axis, then the other width")},
                      {"sketch.polygon", tr("Polygon"), "polygon", tr("Click the center, then a corner")}}),
               small({{"sketch.slot", tr("Slot"), "slot", tr("Click the centers of both ends, then the side")},
                      {"sketch.point", tr("Point"), "sketch-point", tr("Marks places, for example for holes")},
                      {"sketch.text", tr("Text"), "sketch-text", tr("Click where the text starts")}}),
               large({"sketch.project", tr("Project\nGeom"), "project-edge", tr("Click edges of the model to use them (P)")})}},
             {tr("Modify"),
              {small({{"sketch.fillet", tr("Fillet"), "sketch-fillet", tr("Rounds corners where two lines meet")},
                      {"sketch.chamfer", tr("Chamfer"), "sketch-chamfer", tr("Cuts corners where two lines meet")}}),
               small({{"sketch.trim", tr("Trim"), "trim", tr("Click the piece to remove (X)")},
                      {"sketch.extend", tr("Extend"), "extend", tr("Click near the end to lengthen")},
                      {"sketch.split", tr("Split"), "split", tr("Click where to split")}}),
               small({{"sketch.move", tr("Move / Copy"), "move", onSelection},
                      {"sketch.rotate", tr("Rotate / Scale"), "rotate", onSelection},
                      {"sketch.offset", tr("Offset"), "offset", onSelection}})}},
             {tr("Pattern"),
              {small({{"sketch.pattern_rect", tr("Rectangular"), "sketch-pattern-rect", onSelection},
                      {"sketch.pattern_circ", tr("Circular"), "sketch-pattern-circ", onSelection},
                      {"sketch.mirror", tr("Mirror"), "sketch-mirror",
                       tr("Select what to mirror, and the mirror line last")}})}},
             {tr("Constrain"),
              {large({"sketch.dimension", tr("Dimension"), "dimension", tr("Sets the size of the selection (D)")}),
               small({{"sketch.coincident", tr("Coincident"), "coincident", onSelection},
                      {"sketch.parallel", tr("Parallel"), "parallel", onSelection},
                      {"sketch.perp", tr("Perpendicular"), "perpendicular", onSelection}}),
               small({{"sketch.tangent", tr("Tangent"), "tangent", onSelection},
                      {"sketch.concentric", tr("Concentric"), "concentric", onSelection},
                      {"sketch.equal", tr("Equal"), "equal", onSelection}}),
               small({{"sketch.horiz", tr("Horizontal"), "horizontal", onSelection},
                      {"sketch.vert", tr("Vertical"), "vertical", onSelection},
                      {"sketch.symmetric", tr("Symmetric"), "symmetric", tr("Select two points and the line between them")}})}},
             {tr("Format"),
              {large({"sketch.construction", tr("Construct"), "construction-line",
                      tr("Turns the selection into construction lines, or draws new ones that way")})}},
             {tr("Exit"),
              {large({"sketch.finish", tr("Finish\nSketch"), "finish-sketch", tr("Keeps the sketch and returns to the model (Esc)")}),
               large({"sketch.cancel", tr("Cancel\nSketch"), "cancel-sketch", tr("Closes the sketch without its changes")})},
              true}}),
        tr("Sketch"));
}

void DesktopWorkspace::EnterSketchMode() {
    inSketch_ = true;
    lastCommand_.clear();
    for (int i = 0; i < ribbon_->count(); ++i) {
        ribbon_->setTabEnabled(i, i == sketchTabIndex_ || ribbon_->tabText(i) == tr("View"));
    }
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
    ribbon_->setCurrentIndex(0);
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
