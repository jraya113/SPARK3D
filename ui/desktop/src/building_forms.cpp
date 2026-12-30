// The panels of the Building tab for whole buildings, levels, and parts that are there already. Those for new parts are in
// building_part_forms.cpp.
#include "building_forms.hpp"

#include "building_fields.hpp"
#include "spark3d/bim/bim_constraints.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/scene_model.hpp"

#include <QComboBox>
#include <QCoreApplication>
#include <QLineEdit>
#include <QSpinBox>

#include <cmath>
#include <utility>

namespace spark3d::ui::desktop {

using bim::IfcDocument;
using bim::IfcElementType;
using bim::Vec3;
using Made = bim::Result<std::string>;

namespace {

// --- The fields for the place and the size of a part that is there already ---

using Changed = bim::Result<bool>;
using Change = std::function<Changed(IfcDocument&)>; // Gives the part what is in the fields

/// The new value of a field, or the exact old one: a rounded number in the panel is no change.
double Kept(const ValueBox* box, double old) {
    return std::abs(Meters(box) - old) > 1e-6 ? Meters(box) : old;
}

/// Where a door or a window is in its wall
Change OpeningFields(ParameterDialog& panel, const std::string& id, const bim::OpeningPlace& old) {
    const auto field = [&panel](const char* name, const QString& label, double meters, double least) {
        return panel.AddLength(QString::fromLatin1(name), label, meters * kMm, least, kFar);
    };
    auto* offset = field("offset", BuildingForms::Tr("From the start of the wall:"), old.offset, 0.0);
    auto* sill = field("sill", BuildingForms::Tr("Above the floor:"), old.sill, 0.0);
    auto* width = field("width", BuildingForms::Tr("Width:"), old.width, 51.0);
    auto* height = field("height", BuildingForms::Tr("Height:"), old.height, 51.0);
    return [=](IfcDocument& made) {
        auto opening = *made.FindElement(id);
        const auto wall = made.FindElement(opening.hostGlobalId);
        const auto put = bim::PutInto(*wall, opening, {Kept(offset, old.offset), Kept(sill, old.sill), Kept(width, old.width), Kept(height, old.height)});
        if (put) {
            made.UpdateElement(opening);
        }
        return put;
    };
}

/// The ends of a wall, a beam, a duct or a pipe
Change RunFields(ParameterDialog& panel, const bim::IfcElement& part, const bim::PartForm& old) {
    const auto tr = [](const char* text) { return BuildingForms::Tr(text); };
    const Vec3 a = old.line.front();
    const Vec3 b = old.line.back();
    const bool isWall = part.type == IfcElementType::Wall;
    const PlaceFields from(panel, QStringLiteral("from"), tr("From X:"), tr("From Y:"), a);
    const PlaceFields to(panel, QStringLiteral("to"), tr("To X:"), tr("To Y:"), b);
    auto* fromZ = panel.AddLength(QStringLiteral("fromZ"), isWall ? tr("Bottom:") : tr("Middle at the start:"), a.z * kMm, -kFar, kFar);
    auto* toZ = panel.AddLength(QStringLiteral("toZ"), tr("Middle at the end:"), b.z * kMm, -kFar, kFar);
    panel.SetShown(toZ, !isWall);
    auto* width = panel.AddLength(QStringLiteral("width"), isWall ? tr("Thickness:") : tr("Width:"), old.width * kMm, 5.0, kFar);
    auto* height = panel.AddLength(QStringLiteral("height"), tr("Height:"), old.height * kMm, 5.0, kFar);
    return [=, id = part.globalId](IfcDocument& made) {
        const double z = Kept(fromZ, a.z);
        auto form = bim::RunForm({Kept(from.x, a.x), Kept(from.y, a.y), z}, {Kept(to.x, b.x), Kept(to.y, b.y), isWall ? z : Kept(toZ, b.z)}, Kept(width, old.width),
                                 Kept(height, old.height));
        return bim::ChangeForm(made, id, std::move(form));
    };
}

/// The bounds of any other part
Change BoxFields(ParameterDialog& panel, const bim::IfcElement& part) {
    const auto tr = [](const char* text) { return BuildingForms::Tr(text); };
    const auto box = part.bounds;
    const PlaceFields at(panel, QStringLiteral("at"), tr("Lowest X:"), tr("Lowest Y:"), box.min);
    auto* z = panel.AddLength(QStringLiteral("atZ"), tr("Bottom:"), box.min.z * kMm, -kFar, kFar);
    auto* sizeX = panel.AddLength(QStringLiteral("sizeX"), tr("Size along X:"), box.SizeX() * kMm, 1.0, kFar);
    auto* sizeY = panel.AddLength(QStringLiteral("sizeY"), tr("Size along Y:"), box.SizeY() * kMm, 1.0, kFar);
    auto* sizeZ = panel.AddLength(QStringLiteral("sizeZ"), tr("Height:"), box.SizeZ() * kMm, 1.0, kFar);
    return [=, id = part.globalId](IfcDocument& made) {
        const Vec3 by{Kept(at.x, box.min.x) - box.min.x, Kept(at.y, box.min.y) - box.min.y, Kept(z, box.min.z) - box.min.z};
        if (by.x != 0.0 || by.y != 0.0 || by.z != 0.0) {
            if (const auto moved = bim::MovePart(made, id, by); !moved) {
                return Changed::Failure(moved.error);
            }
        }
        auto changed = *made.FindElement(id);
        auto& now = changed.bounds;
        now.max.x += Kept(sizeX, box.SizeX()) - box.SizeX();
        now.max.y += Kept(sizeY, box.SizeY()) - box.SizeY();
        now.max.z += Kept(sizeZ, box.SizeZ()) - box.SizeZ();
        made.UpdateElement(changed);
        return Changed::Success(true);
    };
}

Change SizeFields(ParameterDialog& panel, const IfcDocument& building, const bim::IfcElement& part) {
    if (const auto wall = building.FindElement(part.hostGlobalId)) {
        if (const auto place = bim::PlaceIn(*wall, part)) {
            return OpeningFields(panel, part.globalId, *place);
        }
    }
    const bool isRun = part.type == IfcElementType::Wall || part.type == IfcElementType::Beam || part.type == IfcElementType::Duct || part.type == IfcElementType::Pipe;
    const auto form = isRun ? bim::FormOf(part) : std::nullopt;
    return form && form->line.size() == 2 ? RunFields(panel, part, *form) : BoxFields(panel, part);
}

} // namespace

QString BuildingForms::Tr(const char* text) {
    return QCoreApplication::translate("spark3d::ui::desktop::Building", text);
}

void BuildingForms::Prepare(ParameterDialog& panel) const {
    panel.SetEvaluator(host_.evaluate);
}

bool BuildingForms::Run(ParameterDialog& panel, IfcDocument& building, std::string& id, const Make& make) {
    IfcDocument trial;
    std::string made;
    panel.SetCheck([&]() {
        trial = building;
        const auto out = make(trial);
        made = out.value;
        return out ? QString() : QString::fromStdString(out.error);
    });
    if (!panel.Run()) {
        return false;
    }
    building = std::move(trial);
    id = made;
    return true;
}

bool BuildingForms::AskNew(IfcDocument& building, bool replaces) {
    ParameterDialog panel(Tr("New Building"), host_.window);
    Prepare(panel);
    auto* start = panel.AddChoice(QStringLiteral("start"), Tr("Start with:"), {Tr("Empty levels"), Tr("Example: office"), Tr("Example: house with a gable roof"), Tr("Example: tower")});
    auto* name = panel.AddText(QStringLiteral("buildingName"), Tr("Name:"), Tr("Building"));
    auto* levels = panel.AddCount(QStringLiteral("levels"), Tr("Levels:"), 2, 1, 60);
    auto* height = panel.AddLength(QStringLiteral("storyHeight"), Tr("Height of a story:"), 3000.0, 1000.0, 20000.0);
    const auto show = [&]() {
        panel.SetShown(levels, start->currentIndex() == 0 || start->currentIndex() == 3);
        panel.SetShown(height, start->currentIndex() == 0);
    };
    QObject::connect(start, &QComboBox::currentIndexChanged, &panel, show);
    show();
    if (replaces) {
        panel.SetHint(Tr("This takes the place of the building in this document. Undo brings it back."));
    }
    std::string none;
    return Run(panel, building, none, [&](IfcDocument& made) {
        switch (start->currentIndex()) {
        case 1: made = bim::BimViewerSession::BuildDemoOfficeBuilding(); break;
        case 2: made = bim::BimViewerSession::BuildGableHouseTemplate(); break;
        case 3: made = bim::BimViewerSession::BuildTowerTemplate(levels->value()); break;
        default: made = bim::EmptyBuilding({}, levels->value(), Meters(height)); break;
        }
        made.SetProjectName(TextOf(name));
        return Made::Success({});
    });
}

bool BuildingForms::AskLevel(IfcDocument& building, std::string& levelId) {
    const auto old = building.FindLevel(levelId);
    ParameterDialog panel(old ? Tr("Edit Level") : Tr("Level"), host_.window);
    Prepare(panel);
    double top = 0.0;
    double story = 3.0;
    for (const auto& level : building.Levels()) {
        story = level.elevationMeters > top ? level.elevationMeters - top : story;
        top = std::max(top, level.elevationMeters);
    }
    const QString next = Tr("Level %1").arg(building.Levels().size() + 1);
    auto* name = panel.AddText(QStringLiteral("levelName"), Tr("Name:"), old ? QString::fromStdString(old->name) : next);
    auto* height = panel.AddLength(QStringLiteral("elevation"), Tr("Height above zero:"),
                                   (old ? old->elevationMeters : building.Levels().empty() ? 0.0 : top + story) * kMm, -kFar, kFar);
    return Run(panel, building, levelId, [&](IfcDocument& made) {
        if (TextOf(name).empty()) {
            return Made::Failure(Tr("The level needs a name.").toStdString());
        }
        if (!old) {
            const auto id = bim::NewLevelId(made);
            made.AddLevel({id, TextOf(name), Meters(height)});
            return Made::Success(id);
        }
        bim::BimConstraints::AdjustLevelElevation(made, old->globalId, Meters(height));
        made.UpdateLevel({old->globalId, TextOf(name), Meters(height)});
        return Made::Success(old->globalId);
    });
}

bool BuildingForms::AskEdit(IfcDocument& building, const std::string& id) {
    const auto old = building.FindElement(id);
    if (!old) {
        return false;
    }
    ParameterDialog panel(QString::fromStdString(old->name), host_.window);
    Prepare(panel);
    auto* name = panel.AddText(QStringLiteral("partName"), Tr("Name:"), QString::fromStdString(old->name));
    auto* material = panel.AddText(QStringLiteral("material"), Tr("Material:"), QString::fromStdString(old->materialName));
    auto* phase = panel.AddChoice(QStringLiteral("phase"), Tr("Phase:"), {Tr("Existing"), Tr("New"), Tr("Demolished")});
    phase->setCurrentIndex(static_cast<int>(old->phase));
    const auto change = SizeFields(panel, building, *old);
    panel.SetHint(Tr("%1, %2 m³").arg(Tr(bim::KindName(old->type))).arg(bim::SolidVolume(*old), 0, 'f', 3));
    std::string same;
    return Run(panel, building, same, [&](IfcDocument& made) {
        if (TextOf(name).empty()) {
            return Made::Failure(Tr("The part needs a name.").toStdString());
        }
        if (const auto changed = change(made); !changed) {
            return Made::Failure(changed.error);
        }
        auto part = *made.FindElement(id);
        part.name = TextOf(name);
        part.materialName = TextOf(material);
        part.phase = static_cast<bim::BimPhase>(phase->currentIndex());
        made.UpdateElement(part);
        return Made::Success(id);
    });
}

bool BuildingForms::AskCopy(IfcDocument& building, std::string& id) {
    const auto old = building.FindElement(id);
    if (!old) {
        return false;
    }
    ParameterDialog panel(Tr("Copy %1").arg(QString::fromStdString(old->name)), host_.window);
    Prepare(panel);
    const LevelChoice on(panel, "level", Tr("To level:"), building, old->levelGlobalId);
    auto* x = panel.AddLength(QStringLiteral("byX"), Tr("Along X:"), 0.0, -kFar, kFar);
    auto* y = panel.AddLength(QStringLiteral("byY"), Tr("Along Y:"), 0.0, -kFar, kFar);
    auto* z = panel.AddLength(QStringLiteral("byZ"), Tr("Up:"), 0.0, -kFar, kFar);
    const std::string from = id;
    return Run(panel, building, id, [&](IfcDocument& made) {
        if (on.Id() == old->levelGlobalId && x->value() == 0.0 && y->value() == 0.0 && z->value() == 0.0) {
            return Made::Failure(Tr("Choose another level or a distance, or the copy lies in the same place.").toStdString());
        }
        return bim::CopyPart(made, from, {Meters(x), Meters(y), Meters(z)}, on.Id());
    });
}

} // namespace spark3d::ui::desktop
