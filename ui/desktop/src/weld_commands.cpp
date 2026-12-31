// Weld All Joints: finds the places where parts meet and proposes a weld for each.
#include "weld_commands.hpp"

#include "parameter_dialog.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/viewport/measurement.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QApplication>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QSignalBlocker>

#include <algorithm>

namespace spark3d::ui::desktop {

namespace {

QString Tr(const char* text) {
    return DesktopWorkspace::tr(text);
}

} // namespace

QString WeldText(const document::WeldFacts& facts, document::LengthUnit unit) {
    QStringList lines;
    const QString volume = viewport::VolumeText(facts.volume, unit, 1);
    if (facts.kind == document::WeldKind::Spot) {
        lines << Tr("%1 spots").arg(facts.pieces);
    } else if (facts.length > 0.0) {
        lines << Tr("Length %1, volume %2").arg(viewport::LengthText(facts.length, unit), volume);
    } else {
        lines << Tr("Volume %1").arg(volume);
    }
    if (facts.pieces > 1 && facts.kind != document::WeldKind::Spot) {
        lines << Tr("%1 pieces").arg(facts.pieces);
    }
    if (facts.gap > 1.0e-3) {
        lines << Tr("The parts are up to %1 apart").arg(viewport::LengthText(facts.gap, unit));
    }
    if (facts.wasPrepared) {
        lines << Tr("Fills the groove that the parts have already");
    }
    if (facts.standsOver) {
        lines << Tr("The weld is larger than a face beside it");
    }
    return lines.join(QLatin1Char('\n'));
}

QString WeldCommands::LineOf(const document::FeatureNode& weld) const {
    const auto value = [&](const char* name) {
        const auto found = weld.parameters.find(name);
        return found == weld.parameters.end() ? 0.0 : found->second;
    };
    QString how = WeldKindNames().value(static_cast<int>(value(document::param::kKind)));
    if (value(document::param::kLeg) > 0.0) {
        how += QLatin1Char(' ') + viewport::LengthText(value(document::param::kLeg), workspace_.Unit());
    }
    if (value(document::param::kAllAround) != 0.0) {
        how = Tr("%1 all around").arg(how);
    } else if (value(document::param::kBothSides) != 0.0) {
        how = Tr("%1 on both sides").arg(how);
    }
    return Tr("%1: %2 and %3").arg(how, workspace_.NameOfPart(weld.targetBodyId), workspace_.NameOfPart(weld.toolBodyId));
}

void WeldCommands::Add(const std::vector<document::FeatureNode>& welds) {
    // One after the other, so that a weld that fails does not take the others with it.
    const auto next = workspace_.session_.Copy();
    std::size_t made = 0;
    QStringList problems;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    for (const auto& weld : welds) {
        const auto added = next->AddFeature(weld);
        if (added.ok) {
            ++made;
        } else {
            problems << LineOf(weld) + QStringLiteral(". ") + QString::fromStdString(added.error);
        }
    }
    QApplication::restoreOverrideCursor();
    if (made > 0) {
        workspace_.Report(workspace_.session_.Adopt("Weld All Joints", *next), made == 1 ? Tr("Added one weld.") : Tr("Added %1 welds.").arg(made));
    }
    if (!problems.empty()) {
        workspace_.Refuse(Tr("Could not make these welds:") + QLatin1Char('\n') + problems.join(QLatin1Char('\n')));
    }
}

void WeldCommands::WeldAll() {
    auto& session = workspace_.session_;
    std::vector<std::string> all;
    for (const auto& body : session.ListBodies()) {
        if (!document::WeldOf(session, body.id)) {
            all.push_back(body.id);
        }
    }
    if (all.size() < 2) {
        workspace_.Refuse(Tr("Weld All Joints needs at least 2 parts."));
        return;
    }
    auto chosen = workspace_.SelectedBodies();
    std::erase_if(chosen, [&](const std::string& id) { return std::find(all.begin(), all.end(), id) == all.end(); });
    ParameterDialog panel(Tr("Weld All Joints"), &workspace_);
    auto* where = panel.AddChoice(QStringLiteral("where"), Tr("Parts:"), {Tr("All parts")});
    if (chosen.size() > 1) {
        where->addItem(Tr("The selected parts"));
        where->setCurrentIndex(1);
    }
    auto* gap = panel.AddLength(QStringLiteral("mostGap"), Tr("Largest gap between the parts:"), document::WeldRule{}.mostGap, 0.0, 20.0);
    auto* share = panel.AddRatio(QStringLiteral("legShare"), Tr("Fillet leg by thickness:"), document::WeldRule{}.legShare, 0.1, 2.0);
    auto* text = panel.AddText(QStringLiteral("text"), Tr("Filler:"), {});
    text->setPlaceholderText(Tr("Such as ER70S-6"));
    auto* list = panel.AddList(QStringLiteral("welds"), Tr("Welds:"), false);
    auto* note = panel.AddNote(QStringLiteral("facts"));

    std::vector<document::FeatureNode> welds;
    struct Asked {
        int where = -1;
        double gap = 0.0;
        double share = 0.0;
        bool operator==(const Asked&) const = default;
    } asked;
    const auto look = [&]() {
        const Asked now{where->currentIndex(), gap->value(), share->value()};
        if (now == asked) {
            return;
        }
        asked = now;
        document::WeldRule rule;
        rule.mostGap = now.gap;
        rule.legShare = now.share;
        QApplication::setOverrideCursor(Qt::WaitCursor);
        auto found = document::ProposeWelds(session, now.where == 1 ? chosen : all, rule);
        QApplication::restoreOverrideCursor();
        welds = std::move(found.value);
        const QSignalBlocker quiet(list);
        list->clear();
        for (const auto& weld : welds) {
            auto* item = new QListWidgetItem(LineOf(weld), list);
            item->setCheckState(Qt::Checked);
        }
        note->setText(!found.ok       ? QString::fromStdString(found.error)
                      : welds.empty() ? Tr("No parts meet here that are not welded yet.")
                                      : Tr("%1 welds").arg(welds.size()));
    };
    look();
    QObject::connect(&panel, &ParameterDialog::ValueChanged, &panel, look);
    if (!panel.Run()) {
        return;
    }
    std::vector<document::FeatureNode> kept;
    for (int i = 0; i < list->count(); ++i) {
        if (list->item(i)->checkState() == Qt::Checked) {
            kept.push_back(welds.at(static_cast<std::size_t>(i)));
            kept.back().text = text->text().trimmed().toStdString();
        }
    }
    if (!kept.empty()) {
        Add(kept);
    }
}

} // namespace spark3d::ui::desktop
