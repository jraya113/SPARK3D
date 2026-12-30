// The Building tab: what is different between the building and an older version of it
#include "building_coordination.hpp"

#include "background_work.hpp"
#include "building_fields.hpp"
#include "building_forms.hpp"
#include "building_table.hpp"
#include "parameter_dialog.hpp"
#include "picked_file.hpp"
#include "spark3d/bim_engines/building_files.hpp"

#include <QTreeWidget>

#include <algorithm>
#include <map>

namespace spark3d::ui::desktop {

namespace {

constexpr int kId = Qt::UserRole;
constexpr const char* kOldPrefix = "OLD:"; // Of parts that are only in the older version
constexpr bim::PartColor kAdded{46, 160, 67, 255};
constexpr bim::PartColor kChanged{240, 160, 30, 255};
constexpr bim::PartColor kRemoved{215, 58, 73, 140};

QString NameOf(bim::DiffKind kind) {
    switch (kind) {
    case bim::DiffKind::Added: return BuildingCoordination::tr("Added");
    case bim::DiffKind::Removed: return BuildingCoordination::tr("Removed");
    default: return BuildingCoordination::tr("Changed");
    }
}

/// The words of bim::ElementDiffEntry::changes for the user
QString NameOf(const std::string& change) {
    static const std::map<std::string, const char*> kNames{
        {"place", QT_TRANSLATE_NOOP("spark3d::ui::desktop::BuildingCoordination", "place")}, {"shape", QT_TRANSLATE_NOOP("spark3d::ui::desktop::BuildingCoordination", "shape")},
        {"material", QT_TRANSLATE_NOOP("spark3d::ui::desktop::BuildingCoordination", "material")}, {"phase", QT_TRANSLATE_NOOP("spark3d::ui::desktop::BuildingCoordination", "phase")},
        {"type", QT_TRANSLATE_NOOP("spark3d::ui::desktop::BuildingCoordination", "type")}, {"name", QT_TRANSLATE_NOOP("spark3d::ui::desktop::BuildingCoordination", "name")},
        {"level", QT_TRANSLATE_NOOP("spark3d::ui::desktop::BuildingCoordination", "level")}};
    const auto known = kNames.find(change);
    return known == kNames.end() ? QString::fromStdString(change) : BuildingCoordination::tr(known->second);
}

} // namespace

void BuildingCoordination::Compare() {
    const QString file = AskFile(tr("Compare with an Older Version"));
    if (file.isEmpty()) {
        return;
    }
    const PickedFile picked(file);
    if (!picked.Error().isEmpty()) {
        host_.refuse(picked.Error());
        return;
    }
    const std::filesystem::path path(picked.ReadablePath().toStdU16String());
    bim::Result<bim::IfcDocument> old;
    if (!RunInBackground(host_.window, tr("Compare"), tr("Reading %1…").arg(ShownFile(file)), QStringLiteral("buildingProgress"),
                         [&](const std::atomic<bool>&) { old = bim_engines::OpenBuilding(path, host_.dwgProgram()); })) {
        return;
    }
    if (!old) {
        host_.refuse(tr("%1 could not be opened: %2").arg(ShownFile(file), QString::fromStdString(old.error)));
        return;
    }
    ShowDifferences(old.value, ShownFile(file));
}

void BuildingCoordination::ShowDifferences(const bim::IfcDocument& old, const QString& file) {
    const auto report = bim::BimModelDiff::Compare(old, *host_.building());
    ParameterDialog panel(tr("Compare"), ParameterDialog::HostOr(host_.window));
    auto* table = AddTable(panel, "differences", {tr("Difference"), tr("Part"), tr("What"), tr("Volume")});
    auto both = *host_.building();
    std::map<std::string, bim::PartColor> colors;
    for (const auto& each : report.entries) {
        std::string id = each.globalId;
        if (each.kind == bim::DiffKind::Removed) {
            auto part = *old.FindElement(id);
            part.form.reset(); // It stays as it was.
            part.hostGlobalId.clear();
            id = part.globalId = kOldPrefix + id;
            both.AddElement(part);
        }
        colors[id] = each.kind == bim::DiffKind::Added ? kAdded : each.kind == bim::DiffKind::Removed ? kRemoved : kChanged;
        QStringList changes;
        for (const auto& change : each.changes) {
            changes << NameOf(change);
        }
        auto* row = new QTreeWidgetItem(table, {NameOf(each.kind), QString::fromStdString(each.name), changes.join(QStringLiteral(", ")),
                                                std::abs(each.deltaVolumeM3) < 0.0005 ? QString() : tr("%1 m³").arg(each.deltaVolumeM3, 0, 'f', 3)});
        row->setData(0, kId, QString::fromStdString(id));
    }
    FitColumns(table);
    connect(table, &QTreeWidget::currentItemChanged, &panel, [&](QTreeWidgetItem* row) {
        if (row) {
            host_.select({row->data(0, kId).toString().toStdString()});
        }
    });
    host_.showCompared(both, std::move(colors));
    panel.SetHint(report.HasChanges() ? tr("Compared with %1: %2 added (green), %3 changed (orange), %4 removed (red).")
                                            .arg(file).arg(report.addedCount).arg(report.modifiedCount).arg(report.removedCount)
                                      : tr("There is no difference to %1.").arg(file));
    panel.OnlyClose();
    static_cast<void>(panel.Run());
    auto selected = host_.selected();
    if (std::erase_if(selected, [](const auto& id) { return id.starts_with(kOldPrefix); }) > 0) {
        host_.select(std::move(selected));
    }
    host_.redraw();
}

} // namespace spark3d::ui::desktop
