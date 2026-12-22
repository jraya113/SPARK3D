#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "ribbon_builder.hpp"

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
                          [this, command]() { ExecuteRegistryCommand(command); }};
    };
    const auto prepare = [this](QToolButton* button, const Tool& tool) {
        button->setProperty("command", QString::fromLatin1(tool.command));
        button->setToolTip(tool.tip);
        button->setCheckable(true);
        button->setEnabled(false);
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
                                         QStringLiteral("sketch"), [this]() { OnStartFaceSketch(); }});
    modelControls_.push_back(start);

    const QString onSelection = tr("Select what this applies to first, then click here.");
    sketchTabIndex_ = ribbon_->addTab(
        MakeRibbonTab(
            ribbon_,
            {{tr("Sketch"), {start}},
             {tr("Create"),
              {large({"sketch.line", tr("Line"), "line", tr("Click the start, then every next corner (L)")}),
               large({"sketch.circle", tr("Circle"), "circle", tr("Click the center, then the edge (C)")}),
               large({"sketch.arc", tr("Arc"), "arc", tr("Click the center, the start and the end")}),
               large({"sketch.rect", tr("Rect"), "rect", tr("Click two opposite corners (Shift+R)")}),
               large({"sketch.spline", tr("Spline"), "spline", tr("Click points, and double-click the last one")}),
               large({"sketch.project", tr("Project\nGeom"), "axis", tr("Click edges of the model to use them (P)")})}},
             {tr("Modify"),
              {small({{"sketch.trim", tr("Trim"), "trim", tr("Click the piece to remove")},
                      {"sketch.extend", tr("Extend"), "axis", tr("Click near the end to lengthen")},
                      {"sketch.split", tr("Split"), "trim", tr("Click where to split")}}),
               small({{"sketch.move", tr("Move / Copy"), "extrude", onSelection},
                      {"sketch.rotate", tr("Rotate / Scale"), "revolve", onSelection},
                      {"sketch.offset", tr("Offset"), "shell", onSelection}})}},
             {tr("Pattern"),
              {small({{"sketch.pattern_rect", tr("Rectangular"), "box", onSelection},
                      {"sketch.pattern_circ", tr("Circular"), "circle", onSelection},
                      {"sketch.mirror", tr("Mirror"), "mirror",
                       tr("Select what to mirror, and the mirror line last")}})}},
             {tr("Constrain"),
              {large({"sketch.dimension", tr("Dimension"), "dimension", tr("Sets the size of the selection (D)")}),
               small({{"sketch.coincident", tr("Coincident"), "sketch", onSelection},
                      {"sketch.parallel", tr("Parallel"), "line", onSelection},
                      {"sketch.perp", tr("Perpendicular"), "plane", onSelection}}),
               small({{"sketch.tangent", tr("Tangent"), "circle", onSelection},
                      {"sketch.concentric", tr("Concentric"), "circle", onSelection},
                      {"sketch.equal", tr("Equal"), "dimension", onSelection}}),
               small({{"sketch.horiz", tr("Horizontal"), "axis", onSelection},
                      {"sketch.vert", tr("Vertical"), "axis", onSelection},
                      {"sketch.symmetric", tr("Symmetric"), "mirror", tr("Select two points and the line between them")}})}},
             {tr("Format"),
              {large({"sketch.construction", tr("Construct"), "plane",
                      tr("Turns the selection into construction lines, or draws new ones that way")})}},
             {tr("Exit"),
              {large({"sketch.finish", tr("Finish\nSketch"), "sketch", tr("Keeps the sketch and returns to the model (Esc)")}),
               large({"sketch.cancel", tr("Cancel\nSketch"), "delete", tr("Closes the sketch without its changes")})}}}),
        tr("Sketch"));
}

void DesktopWorkspace::EnterSketchMode() {
    inSketch_ = true;
    for (int i = 0; i < ribbon_->count(); ++i) {
        ribbon_->setTabEnabled(i, i == sketchTabIndex_);
    }
    ribbon_->setCurrentIndex(sketchTabIndex_);
    ribbon_->tabBar()->setTabTextColor(sketchTabIndex_, QColor(QStringLiteral("#1e7e34")));
    for (auto* action : sketchShortcuts_) {
        action->setEnabled(true);
    }
    for (auto* action : modelShortcuts_) {
        action->setEnabled(false);
    }
    for (auto* button : sketchButtons_) {
        button->setEnabled(true);
    }
    for (auto* control : modelControls_) {
        control->setEnabled(false);
    }
    ShowSketchCanvas(true);
    UpdateSketchButtons();
    errorLabel_->clear();
    UpdateDocumentTitle();
    emit StatusMessage(tr("Sketch started. Pick a tool, or project edges of the model."));
}

void DesktopWorkspace::ExitSketchMode() {
    inSketch_ = false;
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
    dofStatusLabel_->setText(tr("Sketch DOF: —"));
    emit SketchStateChanged();
}

} // namespace spark3d::ui::desktop
