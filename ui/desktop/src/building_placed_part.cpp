// The panel of the Building tab that puts a part from a file into the building.
#include "building_forms.hpp"

#include "background_work.hpp"
#include "building_way_fields.hpp"
#include "file_dialogs.hpp"
#include "own_files.hpp"
#include "picked_file.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim_engines/part_shapes.hpp"

#include <QFileInfo>
#include <QLineEdit>

#include <algorithm>
#include <filesystem>
#include <optional>

namespace spark3d::ui::desktop {

using bim::IfcDocument;
using bim::IfcElementType;
using bim::Vec3;
using Made = bim::Result<std::string>;

namespace {

struct PlacedPart {
    QString name;
    bim::ElementMesh shape; // In meters
};

/// Empty when the user changed their mind, or with the reason in `problem`.
std::optional<PlacedPart> AskPartFile(QWidget* window, QString& problem) {
    const QString title = BuildingForms::Tr("Place Part");
    const QString file = files::OpenFileName(ParameterDialog::HostOr(window), title, {}, BuildingForms::Tr("Parts (%1 *.step *.stp)").arg(ModelPatterns()));
    if (file.isEmpty()) {
        return std::nullopt;
    }
    const PickedFile picked(file);
    if (!picked.Error().isEmpty()) {
        problem = picked.Error();
        return std::nullopt;
    }
    const std::filesystem::path path(picked.ReadablePath().toStdU16String());
    bim::Result<bim::ElementMesh> read;
    if (!RunInBackground(window, title, BuildingForms::Tr("Reading %1…").arg(ShownFile(file)), QStringLiteral("placedPartProgress"),
                         [&](const std::atomic<bool>&) { read = bim_engines::PartShapeFrom(path); })) {
        return std::nullopt;
    }
    if (!read) {
        problem = BuildingForms::Tr("%1 could not be placed: %2").arg(ShownFile(file), QString::fromStdString(read.error));
        return std::nullopt;
    }
    return PlacedPart{QFileInfo(ShownFile(file)).completeBaseName(), std::move(read.value)};
}

/// Puts a part with its middle over `at` and its bottom at `at.z`.
Made PutPart(IfcDocument& made, bim::IfcElement part, const Vec3& at, double degrees) {
    const Vec3 middle = part.bounds.Center();
    const Vec3 by{at.x - middle.x, at.y - middle.y, at.z - part.bounds.min.z};
    made.AddElement(part);
    if (const auto moved = bim::MovePart(made, part.globalId, by); !moved) {
        return Made::Failure(moved.error);
    }
    if (degrees != 0.0) {
        if (const auto turned = bim::TurnParts(made, {part.globalId}, at, degrees); !turned) {
            return Made::Failure(turned.error);
        }
    }
    return Made::Success(part.globalId);
}

} // namespace

bool BuildingForms::AskPlacedPart(IfcDocument& building, const std::string& level, std::string& id) {
    static constexpr IfcElementType kKinds[] = {IfcElementType::Generic, IfcElementType::Railing, IfcElementType::Column, IfcElementType::Beam, IfcElementType::Stair, IfcElementType::CurtainWall};
    QString problem;
    const auto part = AskPartFile(host_.window, problem);
    if (!part) {
        if (!problem.isEmpty() && host_.refuse) {
            host_.refuse(problem);
        }
        return false;
    }
    ParameterDialog panel(Tr("Place Part"), host_.window);
    Prepare(panel);
    auto* name = panel.AddText(QStringLiteral("partName"), Tr("Name:"), part->name);
    QStringList kinds;
    for (const auto kind : kKinds) {
        kinds << Tr(bim::KindName(kind));
    }
    auto* kind = panel.AddChoice(QStringLiteral("kind"), Tr("Kind:"), kinds);
    const LevelChoice on(panel, "level", Tr("Level:"), building, level);
    BuildingClicks clicks(host_.view, BuildingClicks::Kind::Points, panel.Unit());
    const WayChoice way(panel, clicks, Tr("Typed"));
    const PlaceFields at(panel, QStringLiteral("at"), Tr("Middle X:"), Tr("Middle Y:"), {});
    auto* above = panel.AddLength(QStringLiteral("above"), Tr("Bottom above the level:"), 0.0, -kFar, kFar);
    auto* angle = panel.AddAngle(QStringLiteral("angle"), Tr("Turned, counterclockwise:"), 0.0, -360.0, 360.0);
    auto* material = AddMaterial(panel, QStringLiteral("material"), Tr("Material:"), Tr("Steel"));
    way.OnChoice(panel, [&]() { at.SetShown(panel, way.IsTyped()); });
    const auto make = [&](IfcDocument& made) {
        auto last = NothingClicked();
        const auto base = made.FindLevel(on.Id());
        for (Vec3 place : way.IsClicked() ? clicks.Points() : std::vector{at.At()}) {
            place.z = (base ? base->elevationMeters : 0.0) + Meters(above);
            bim::IfcElement element;
            element.type = kKinds[static_cast<std::size_t>(std::max(0, kind->currentIndex()))];
            element.globalId = bim::NewPartId(made, element.type);
            element.name = TextOf(name).empty() ? bim::NewPartName(made, element.type) : TextOf(name);
            element.levelGlobalId = on.Id();
            element.materialName = TextOf(material);
            bim::SetShape(element, part->shape);
            last = PutPart(made, std::move(element), place, angle->value());
            if (!last) {
                break;
            }
        }
        return last;
    };
    return Run(panel, building, id, make, &clicks, [&]() { return on.Id(); });
}

} // namespace spark3d::ui::desktop
