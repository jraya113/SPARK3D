// Fill Holes: puts screws into every hole that goes through several parts.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "parameter_dialog.hpp"
#include "spark3d/document/fastener_fill.hpp"
#include "spark3d/document/feature_params.hpp"

#include <QApplication>
#include <QComboBox>
#include <QLabel>

#include <map>

namespace spark3d::ui::desktop {

void DesktopWorkspace::OnFillHoles() {
    const std::vector<std::string> chosen = SelectedBodies();
    ParameterDialog panel(tr("Fill Holes"), this);
    auto* where = panel.AddChoice(QStringLiteral("where"), tr("Holes:"), {tr("All holes")});
    if (!chosen.empty()) {
        where->addItem(tr("Through the selected parts"));
        where->setCurrentIndex(1);
    }
    const auto* head = panel.AddChoice(QStringLiteral("head"), tr("Heads on flat faces:"), {tr("Hex head"), tr("Socket head"), tr("Countersunk")});
    const auto* sizes = panel.AddChoice(QStringLiteral("sizes"), tr("Sizes:"), {tr("What fits best"), tr("Metric"), tr("Inch")});
    auto* note = panel.AddNote(QStringLiteral("facts"));
    document::FastenerPlan plan;
    const auto look = [&]() {
        document::FastenerFillOptions options;
        options.head = static_cast<generators::BoltHead>(head->currentIndex());
        options.sizes = static_cast<document::FastenerFillOptions::Sizes>(sizes->currentIndex());
        if (where->currentIndex() == 1) {
            options.bodyIds = chosen;
        }
        QApplication::setOverrideCursor(Qt::WaitCursor);
        plan = document::PlanFasteners(session_, options);
        QApplication::restoreOverrideCursor();
        std::map<std::string, std::size_t> bySize;
        for (const auto& joint : plan.joints) {
            if (const auto* size = generators::FindBoltSize(joint.parameters.at(document::param::kDiameter))) {
                bySize[generators::BoltThreadName(*size)] += joint.targetFaceIds.size();
            }
        }
        QStringList lines;
        for (const auto& [name, count] : bySize) {
            lines << tr("%1 x %2").arg(count).arg(QString::fromStdString(name));
        }
        if (plan.joints.empty()) {
            lines << tr("No hole goes through two parts and still needs a screw.");
        }
        if (plan.filled > 0) {
            lines << tr("Filled already: %1").arg(plan.filled);
        }
        if (plan.skipped > 0) {
            lines << tr("No standard screw fits: %1").arg(plan.skipped);
        }
        note->setText(lines.join(QLatin1Char('\n')));
    };
    look();
    connect(&panel, &ParameterDialog::ValueChanged, &panel, look);
    panel.SetCheck([&]() { return plan.joints.empty() ? tr("There is no hole to fill.") : QString(); });
    if (!panel.Run()) {
        return;
    }
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const auto added = session_.AddFeatures(plan.joints);
    QApplication::restoreOverrideCursor();
    Report(added, plan.bolts == 1 ? tr("Added one screw.") : tr("Added %1 screws.").arg(plan.bolts));
}

} // namespace spark3d::ui::desktop
