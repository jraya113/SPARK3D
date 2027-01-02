// The panels of the Building tab for parts that are there already.
#include "building_forms.hpp"

#include "building_clicks.hpp"
#include "building_device_fields.hpp"
#include "building_fields.hpp"
#include "building_section_fields.hpp"
#include "building_shape_fields.hpp"
#include "building_type_fields.hpp"
#include "spark3d/bim/building_types.hpp"
#include "spark3d/bim/part_marks.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/part_amounts.hpp"
#include "spark3d/bim/heat_loss.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/site_parts.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QSpinBox>

#include <algorithm>
#include <cmath>
#include <optional>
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
    auto* round = panel.AddCheck(QStringLiteral("round"), tr("Round"), old.isRound);
    panel.SetShown(round, part.type == IfcElementType::Duct);
    return [=, id = part.globalId](IfcDocument& made) {
        const double z = Kept(fromZ, a.z);
        auto form = old;
        form.isRound = round->isChecked();
        form.line = {{Kept(from.x, a.x), Kept(from.y, a.y), z}, {Kept(to.x, b.x), Kept(to.y, b.y), isWall ? z : Kept(toZ, b.z)}};
        form.width = Kept(width, old.width);
        form.height = form.isRound ? form.width : Kept(height, old.height);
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
    if (auto special = SpecialFields(panel, building, part)) {
        return special;
    }
    const bool isRun = part.type == IfcElementType::Wall || part.type == IfcElementType::Beam || part.type == IfcElementType::Duct || part.type == IfcElementType::Pipe;
    const auto form = isRun ? bim::FormOf(part) : std::nullopt;
    return form && form->line.size() == 2 ? RunFields(panel, part, *form) : BoxFields(panel, part);
}

/// Which way a door opens, as plans show it
struct SwingFields {
    SwingFields(ParameterDialog& panel, const bim::IfcElement& door)
        : hinge(panel.AddChoice(QStringLiteral("hinge"), BuildingForms::Tr("Hinges:"), {BuildingForms::Tr("At the start of the wall"), BuildingForms::Tr("At the end of the wall")})),
          opens(panel.AddChoice(QStringLiteral("opens"), BuildingForms::Tr("Opens:"), {BuildingForms::Tr("To the left of the wall"), BuildingForms::Tr("To the right of the wall")})) {
        const auto is = [&](const char* key, const char* value) {
            const auto found = door.properties.find(key);
            return found != door.properties.end() && found->second == value ? 1 : 0;
        };
        hinge->setCurrentIndex(is(bim::kHinge, "end"));
        opens->setCurrentIndex(is(bim::kOpens, "right"));
    }
    void Apply(bim::IfcElement& door) const {
        door.properties[bim::kHinge] = hinge->currentIndex() == 1 ? "end" : "start";
        door.properties[bim::kOpens] = opens->currentIndex() == 1 ? "right" : "left";
    }

    QComboBox* hinge;
    QComboBox* opens;
};

/// By how much parts move, typed or as the way between two clicks
struct WayFields {
    WayFields(ParameterDialog& panel, viewport::ViewportWidget* view)
        : clicks(view, BuildingClicks::Kind::Pairs, panel.Unit()), x(panel.AddLength(QStringLiteral("byX"), BuildingForms::Tr("Along X:"), 0.0, -kFar, kFar)),
          y(panel.AddLength(QStringLiteral("byY"), BuildingForms::Tr("Along Y:"), 0.0, -kFar, kFar)), z(panel.AddLength(QStringLiteral("byZ"), BuildingForms::Tr("Up:"), 0.0, -kFar, kFar)) {
        // Two clicks fill in the fields, so that the user can still make the distance round.
        QObject::connect(&clicks, &BuildingClicks::Changed, &panel, [this]() {
            if (const auto lines = clicks.Lines(); !lines.empty()) {
                const auto& line = lines.back();
                x->setValue((line[1].x - line[0].x) * kMm);
                y->setValue((line[1].y - line[0].y) * kMm);
            }
        });
    }
    [[nodiscard]] Vec3 By() const { return {Meters(x), Meters(y), Meters(z)}; }
    void SetShown(ParameterDialog& panel, bool shown) {
        for (auto* box : {x, y, z}) {
            panel.SetShown(box, shown);
        }
        clicks.SetOn(shown);
    }

    BuildingClicks clicks;
    ValueBox* x;
    ValueBox* y;
    ValueBox* z;
};

std::string LevelOf(const IfcDocument& building, const std::vector<std::string>& ids) {
    const auto part = ids.empty() ? std::nullopt : building.FindElement(ids.front());
    return part ? part->levelGlobalId : std::string();
}

QString TitleOf(const char* what, const IfcDocument& building, const std::vector<std::string>& ids) {
    const auto part = ids.size() == 1 ? building.FindElement(ids.front()) : std::nullopt;
    return BuildingForms::Tr(what).arg(part ? QString::fromStdString(part->name) : BuildingForms::Tr("%1 Parts").arg(ids.size()));
}

/// The middle of parts seen from above
Vec3 MiddleOf(const IfcDocument& building, const std::vector<std::string>& ids) {
    std::optional<bim::Aabb3> all;
    for (const auto& id : ids) {
        if (const auto part = building.FindElement(id)) {
            const auto& b = part->bounds;
            all = all ? bim::Aabb3{{std::min(all->min.x, b.min.x), std::min(all->min.y, b.min.y), std::min(all->min.z, b.min.z)},
                                   {std::max(all->max.x, b.max.x), std::max(all->max.y, b.max.y), std::max(all->max.z, b.max.z)}}
                      : b;
        }
    }
    return all ? all->Center() : Vec3{};
}

} // namespace

/// The panel of a building part
class PartEditing {
public:
    PartEditing(BuildingForms& forms, IfcDocument& building, const std::string& id, const std::optional<bim::IfcElement>& old)
        : forms_(forms), building_(building), id_(id), old_(old) {}

    bool Run();

private:
    void Show();
    bim::Result<std::string> ChangePart(IfcDocument& made);

    BuildingForms& forms_;
    IfcDocument& building_;
    const std::string& id_;
    const std::optional<bim::IfcElement>& old_;
    ParameterDialog panel_{QString::fromStdString(old_->name), forms_.host_.window};
    QLineEdit* name_ = nullptr;
    TypeFields type_{panel_, building_, BuildingForms::Tr("By size and material")};
    std::string oldType_;
    QLineEdit* material_ = nullptr;
    QComboBox* phase_ = nullptr;
    Change change_;
    std::optional<DeviceFields> device_;
    QDoubleSpinBox* warm_ = nullptr; // Rooms
    std::optional<SwingFields> swing_;
    std::optional<TopFields> top_;
    std::optional<SectionFields> section_;
    std::optional<bim::PartForm> oldForm_;
};

bool PartEditing::Run() {
    forms_.Prepare(panel_);
    name_ = panel_.AddText(QStringLiteral("partName"), BuildingForms::Tr("Name:"), QString::fromStdString(old_->name));
    type_.SetKind(old_->type);
    type_.Select(old_->familyTypeId);
    oldType_ = type_.Id();
    material_ = AddMaterial(panel_, QStringLiteral("material"), BuildingForms::Tr("Material:"), QString::fromStdString(old_->materialName));
    phase_ = panel_.AddChoice(QStringLiteral("phase"), BuildingForms::Tr("Phase:"),
                              {BuildingForms::Tr("Existing"), BuildingForms::Tr("New"), BuildingForms::Tr("Demolished")});
    phase_->setCurrentIndex(static_cast<int>(old_->phase));
    change_ = SizeFields(panel_, building_, *old_);
    if (const auto* kind = bim::EquipmentKindOf(*old_)) {
        device_.emplace(panel_, *kind);
        device_->Fill(*old_);
    }
    if (old_->type == IfcElementType::Space) {
        constexpr double kUsual = 20.0;
        warm_ = panel_.AddNumber(QStringLiteral("roomTemperature"), BuildingForms::Tr("Temperature in winter:"),
                                 QStringLiteral(" °C"), bim::RoomTemperatureOf(*old_, kUsual), 0.0, 40.0, 1);
    }
    if (old_->type == IfcElementType::Door) {
        swing_.emplace(panel_, *old_);
    }
    if (BuildingForms::TakesOpenings(*old_)) {
        top_.emplace(panel_, building_, *old_);
    }
    oldForm_ = old_->type == IfcElementType::Beam || old_->type == IfcElementType::Column ? bim::FormOf(*old_) : std::nullopt;
    if (oldForm_) {
        section_.emplace(panel_);
        section_->Select(oldForm_->section, oldForm_->turn);
    }
    QObject::connect(type_.Box(), &QComboBox::currentIndexChanged, &panel_, [this]() { Show(); });
    if (section_) {
        QObject::connect(section_->Box(), &QComboBox::currentIndexChanged, &panel_, [this]() { Show(); });
        Show();
    }
    panel_.SetHint(BuildingForms::Tr("%1, %2 m³")
                       .arg(BuildingForms::Tr(bim::KindName(old_->type)))
                       .arg(BuildingForms::VolumeText(bim::PartAmounts(building_).VolumeOf(*old_))));
    std::string same;
    return forms_.Run(panel_, building_, same, [this](IfcDocument& made) { return ChangePart(made); });
}

void PartEditing::Show() {
    // Another type brings its own sizes, and so does a section.
    const bool isOther = type_.IsChosen() && type_.Id() != oldType_;
    const bool isLayered = bim::HasLayers(old_->type);
    panel_.SetShown(material_, !isOther);
    std::vector<QWidget*> sizes;
    for (const char* field : {"width", isLayered ? "sizeZ" : "height", isLayered ? "sizeZ" : "sizeX", isLayered ? "sizeZ" : "sizeY"}) {
        if (auto* box = panel_.findChild<ValueBox*>(QString::fromLatin1(field))) {
            panel_.SetShown(box, !isOther);
            sizes.push_back(box);
        }
    }
    if (section_) {
        section_->ShowFor(!isOther, sizes);
    }
}

bim::Result<std::string> PartEditing::ChangePart(IfcDocument& made) {
    if (TextOf(name_).empty()) {
        return Made::Failure(BuildingForms::Tr("The part needs a name.").toStdString());
    }
    if (const auto changed = change_(made); !changed) {
        return Made::Failure(changed.error);
    }
    auto part = *made.FindElement(id_);
    part.name = TextOf(name_);
    part.materialName = TextOf(material_);
    part.phase = static_cast<bim::BimPhase>(phase_->currentIndex());
    if (swing_) {
        swing_->Apply(part);
    }
    if (device_) {
        device_->Apply(part);
    }
    if (warm_ && std::abs(warm_->value() - bim::RoomTemperatureOf(*old_, 20.0)) > 1e-6) {
        part.properties[bim::kRoomTemperature] = QString::number(warm_->value(), 'g', 6).toStdString();
    }
    made.UpdateElement(part);
    auto done = top_ ? top_->Apply(made, id_) : Made::Success(id_);
    if (section_ && section_->IsChanged(*oldForm_)) {
        done = section_->Apply(made, {id_}, done);
    }
    if (!done || (type_.IsChosen() && type_.Id() != oldType_)) {
        return type_.Apply(made, {id_}, done);
    }
    const auto now = *made.FindElement(id_);
    if (now.materialName != old_->materialName || now.form != old_->form || now.bounds != old_->bounds) {
        bim::FitTypes(made, {id_});
    }
    return done;
}

bool BuildingForms::AskEdit(IfcDocument& building, const std::string& id) {
    const auto old = building.FindElement(id);
    if (!old) {
        return false;
    }
    if (bim::IsSitePart(*old)) {
        std::string same = id;
        return old->properties.contains(bim::kTerrain) ? AskTerrain(building, same) : AskPropertyLine(building, same);
    }
    return PartEditing(*this, building, id, old).Run();
}

bool BuildingForms::AskEditAll(IfcDocument& building, const std::vector<std::string>& ids) {
    ParameterDialog panel(TitleOf("Edit %1", building, ids), host_.window);
    Prepare(panel);
    TypeFields type(panel, building, Tr("As before"));
    const auto first = building.FindElement(ids.front());
    const bool sameKind = first && std::all_of(ids.begin(), ids.end(), [&](const auto& id) {
        const auto part = building.FindElement(id);
        return part && part->type == first->type;
    });
    type.SetKind(sameKind ? first->type : IfcElementType::Generic);
    auto* material = AddMaterial(panel, QStringLiteral("material"), Tr("Material:"), {});
    material->setPlaceholderText(Tr("As before"));
    auto* phase = panel.AddChoice(QStringLiteral("phase"), Tr("Phase:"), {Tr("As before"), Tr("Existing"), Tr("New"), Tr("Demolished")});
    const bool allWalls = std::all_of(ids.begin(), ids.end(), [&](const auto& id) {
        const auto part = building.FindElement(id);
        return part && part->type == IfcElementType::Wall;
    });
    auto* thickness = panel.AddLength(QStringLiteral("width"), Tr("Thickness (0 leaves it):"), 0.0, 0.0, kFar);
    auto* height = panel.AddLength(QStringLiteral("height"), Tr("Height (0 leaves it):"), 0.0, 0.0, kFar);
    const auto show = [&]() {
        panel.SetShown(material, !type.IsChosen());
        panel.SetShown(thickness, allWalls && !type.IsChosen());
    };
    QObject::connect(type.Box(), &QComboBox::currentIndexChanged, &panel, show);
    show();
    panel.SetShown(height, allWalls);
    std::string none;
    return Run(panel, building, none, [&](IfcDocument& made) {
        for (const auto& id : ids) {
            auto part = made.FindElement(id);
            if (!part) {
                continue;
            }
            if (auto form = allWalls && thickness->value() + height->value() > 0.0 ? bim::FormOf(*part) : std::nullopt; form && form->line.size() == 2) {
                form->width = thickness->value() > 0.0 ? Meters(thickness) : form->width;
                form->height = height->value() > 0.0 ? Meters(height) : form->height;
                if (const auto changed = bim::ChangeForm(made, id, std::move(*form)); !changed) {
                    return Made::Failure(changed.error);
                }
                part = made.FindElement(id);
            }
            if (!TextOf(material).empty()) {
                part->materialName = TextOf(material);
            }
            if (phase->currentIndex() > 0) {
                part->phase = static_cast<bim::BimPhase>(phase->currentIndex() - 1);
            }
            made.UpdateElement(*part);
        }
        if (type.IsChosen()) {
            return type.Apply(made, ids, Made::Success({}));
        }
        if (!TextOf(material).empty() || thickness->value() > 0.0) {
            bim::FitTypes(made, ids);
        }
        return Made::Success({});
    });
}

bool BuildingForms::AskMove(IfcDocument& building, const std::vector<std::string>& ids) {
    ParameterDialog panel(TitleOf("Move %1", building, ids), host_.window);
    Prepare(panel);
    auto* way = panel.AddChoice(QStringLiteral("way"), Tr("What:"), {Tr("Move"), Tr("Turn")});
    WayFields by(panel, host_.view);
    auto* joined = panel.AddCheck(QStringLiteral("joined"), Tr("Keep joined parts joined"), true);
    auto* angle = panel.AddAngle(QStringLiteral("angle"), Tr("Angle, counterclockwise:"), 90.0, -360.0, 360.0);
    const auto show = [&]() {
        const bool turns = way->currentIndex() == 1;
        by.SetShown(panel, !turns);
        panel.SetShown(joined, !turns);
        panel.SetShown(angle, turns);
        if (turns) {
            panel.SetHint(Tr("The parts turn around their middle."));
        }
    };
    QObject::connect(way, &QComboBox::currentIndexChanged, &panel, show);
    show();
    std::string none;
    return Run(
        panel, building, none,
        [&](IfcDocument& made) {
            const auto done = way->currentIndex() == 1 ? bim::TurnParts(made, ids, MiddleOf(building, ids), angle->value())
                              : joined->isChecked()    ? bim::MoveJoined(made, ids, by.By())
                                                       : bim::MoveParts(made, ids, by.By());
            return done ? Made::Success({}) : Made::Failure(done.error);
        },
        &by.clicks, [&]() { return LevelOf(building, ids); });
}

bool BuildingForms::AskCopy(IfcDocument& building, std::vector<std::string>& ids) {
    ParameterDialog panel(TitleOf("Copy %1", building, ids), host_.window);
    Prepare(panel);
    const std::string home = LevelOf(building, ids);
    const LevelChoice on(panel, "level", Tr("To level:"), building, home);
    WayFields by(panel, host_.view);
    by.clicks.SetOn(true);
    auto* copies = panel.AddCount(QStringLiteral("copies"), Tr("Copies:"), 1, 1, 500);
    auto* rows = panel.AddCount(QStringLiteral("rows"), Tr("Rows:"), 1, 1, 500);
    const PlaceFields next(panel, QStringLiteral("row"), Tr("Next row along X:"), Tr("Next row along Y:"), {});
    const auto show = [&]() { next.SetShown(panel, rows->value() > 1); };
    QObject::connect(rows, &QSpinBox::valueChanged, &panel, show);
    show();
    std::vector<std::string> made;
    std::string none;
    const bool isDone = Run(
        panel, building, none,
        [&](IfcDocument& with) {
            const Vec3 step = by.By();
            const Vec3 row = next.At();
            if ((step == Vec3{} && (copies->value() > 1 || on.Id() == home)) || (rows->value() > 1 && row == Vec3{})) {
                return Made::Failure(Tr("Choose another level or a distance, or the copy lies in the same place.").toStdString());
            }
            const auto done = bim::CopyParts(with, ids, {step, copies->value(), row, rows->value()}, on.Id());
            made = done.value;
            return done ? Made::Success({}) : Made::Failure(done.error);
        },
        &by.clicks, [&]() { return home; });
    if (isDone) {
        ids = std::move(made);
    }
    return isDone;
}

} // namespace spark3d::ui::desktop
