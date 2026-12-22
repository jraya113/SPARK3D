#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "ribbon_builder.hpp"

#include <QMessageBox>
#include <QTabWidget>
#include <QToolButton>

namespace spark3d::ui::desktop {

void DesktopWorkspace::BuildInspectTab() {
    ribbon_->addTab(
        MakeRibbonTab(
            ribbon_,
            {{tr("Measure"),
              {MakeLargeButton(this, CommandItem("measureButton", tr("Measure"), "tools.measure",
                                                 tr("Shows the size and the volume of every body")))}},
             {tr("Analysis"),
              {MakeLargeButton(this, {QStringLiteral("validateButton"), tr("Check\nModel"), QStringLiteral("validate"),
                                      [this]() { OnValidate(); }, tr("Looks for faults in the geometry")})}}}),
        tr("Inspect"));
}

void DesktopWorkspace::OnMeasure() {
    const auto bodies = session_.ListBodies();
    if (bodies.empty()) {
        QMessageBox::information(this, tr("Measure"), tr("No solid bodies in document."));
        return;
    }
    QString msg;
    for (const auto& b : bodies) {
        msg += tr("Body: %1\n  Volume: %2 mm³\n  Bounds: %3 × %4 × %5 mm\n  Faces: %6   Edges: %7\n\n")
                   .arg(QString::fromStdString(b.id))
                   .arg(b.volume, 0, 'f', 2)
                   .arg(b.bounds.SizeX(), 0, 'f', 2)
                   .arg(b.bounds.SizeY(), 0, 'f', 2)
                   .arg(b.bounds.SizeZ(), 0, 'f', 2)
                   .arg(b.faceCount)
                   .arg(b.edgeCount);
    }
    if (selection_.kind != viewport::SelectionKind::None) {
        const auto& sel = selection_;
        msg += tr("Selected: %1").arg(QString::fromStdString(sel.label.empty() ? sel.bodyId : sel.label));
    }
    QMessageBox::information(this, tr("Measure"), msg);
}

void DesktopWorkspace::OnValidate() {
    std::string error;
    if (session_.ValidateAll(&error)) {
        emit StatusMessage(tr("No faults found in the model."));
    } else {
        Refuse(QString::fromStdString(error));
    }
}

} // namespace spark3d::ui::desktop
