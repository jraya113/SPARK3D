// The panels of the Building tab.
#include "building_forms.hpp"

#include "parameter_dialog.hpp"
#include "spark3d/bim/authoring.hpp"
#include "spark3d/bim/bim_constraints.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/scene_model.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QLineEdit>
#include <QSpinBox>

#include <algorithm>
#include <cmath>

namespace spark3d::ui::desktop {

using bim::BimAuthoring;
using bim::IfcDocument;
using bim::IfcElementType;
using bim::Vec3;
using Made = bim::Result<std::string>;

namespace {

constexpr double kFar = 1.0e7; // 10 km in mm
constexpr double kMm = 1000.0; // In a meter

/// A choice of the levels, with `chosen` or else the lowest one at first
class LevelChoice {
public:
    LevelChoice(ParameterDialog& panel, const char* name, const QString& label, const IfcDocument& building, const std::string& chosen) {
        QStringList names;
        int at = 0;
        for (const auto& level : building.Levels()) {
            if (level.globalId == chosen) {
                at = static_cast<int>(ids_.size());
            }
            ids_.push_back(level.globalId);
            names << QString::fromStdString(level.name);
        }
        box_ = panel.AddChoice(QString::fromLatin1(name), label, names);
        box_->setCurrentIndex(at);
    }
    [[nodiscard]] std::string Id() const {
        const int at = box_->currentIndex();
        return at >= 0 && at < static_cast<int>(ids_.size()) ? ids_[static_cast<std::size_t>(at)] : std::string();
    }
    void Select(int index) { box_->setCurrentIndex(std::min(index, box_->count() - 1)); }
    [[nodiscard]] QComboBox* Box() const { return box_; }

private:
    std::vector<std::string> ids_;
    QComboBox* box_ = nullptr;
};

/// Two fields for a place seen from above
struct PlaceFields {
    PlaceFields(ParameterDialog& panel, const QString& name, const QString& labelX, const QString& labelY, const Vec3& at)
        : x(panel.AddLength(name + QLatin1Char('X'), labelX, at.x * kMm, -kFar, kFar)), y(panel.AddLength(name + QLatin1Char('Y'), labelY, at.y * kMm, -kFar, kFar)) {}
    [[nodiscard]] Vec3 At() const { return {x->value() / kMm, y->value() / kMm, 0.0}; }
    void SetShown(ParameterDialog& panel, bool shown) const {
        panel.SetShown(x, shown);
        panel.SetShown(y, shown);
    }

    ValueBox* x;
    ValueBox* y;
};

double Meters(const ValueBox* box) {
    return box->value() / kMm;
}

std::string TextOf(const QLineEdit* box) {
    return box->text().trimmed().toStdString();
}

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

bool BuildingForms::AskWall(IfcDocument& building, const std::string& level, std::string& id) {
    ParameterDialog panel(Tr("Wall"), host_.window);
    Prepare(panel);
    const LevelChoice on(panel, "level", Tr("Level:"), building, level);
    QStringList ways{Tr("Between two points")};
    std::vector<const Sketch*> sketches;
    for (const auto& sketch : host_.sketches) {
        if (!sketch.lines.empty()) {
            sketches.push_back(&sketch);
            ways << Tr("Along the lines of %1").arg(sketch.name);
        }
    }
    auto* way = panel.AddChoice(QStringLiteral("way"), Tr("Where:"), ways);
    panel.SetShown(way, ways.size() > 1);
    const PlaceFields from(panel, QStringLiteral("from"), Tr("From X:"), Tr("From Y:"), {});
    const PlaceFields to(panel, QStringLiteral("to"), Tr("To X:"), Tr("To Y:"), {5.0, 0.0, 0.0});
    auto* thickness = panel.AddLength(QStringLiteral("thickness"), Tr("Thickness:"), 200.0, 11.0, 5000.0);
    auto* height = panel.AddLength(QStringLiteral("height"), Tr("Height:"), 2800.0, 101.0, 100000.0);
    auto* material = panel.AddText(QStringLiteral("material"), Tr("Material:"), Tr("Masonry"));
    const auto show = [&]() {
        from.SetShown(panel, way->currentIndex() == 0);
        to.SetShown(panel, way->currentIndex() == 0);
    };
    QObject::connect(way, &QComboBox::currentIndexChanged, &panel, show);
    show();
    return Run(panel, building, id, [&](IfcDocument& made) {
        const int sketch = way->currentIndex() - 1;
        const auto lines = sketch < 0 ? std::vector<Line>{{from.At(), to.At()}} : sketches[static_cast<std::size_t>(sketch)]->lines;
        auto last = Made::Failure(Tr("This sketch has no lines that lie flat.").toStdString());
        for (const auto& line : lines) {
            last = BimAuthoring::AddWallBetween(made, bim::NewPartId(made, IfcElementType::Wall), bim::NewPartName(made, IfcElementType::Wall), on.Id(), line.from,
                                                line.to, Meters(thickness), Meters(height), TextOf(material));
            if (!last) {
                break;
            }
        }
        return last;
    });
}

bool BuildingForms::TakesOpenings(const bim::IfcElement& part) {
    if (part.type != IfcElementType::Wall) {
        return false;
    }
    const auto form = bim::FormOf(part);
    return form && form->line.size() == 2;
}

bool BuildingForms::AskOpening(IfcDocument& building, std::string& id) {
    std::vector<std::string> walls;
    QStringList names;
    for (const auto& part : building.Elements()) {
        if (TakesOpenings(part)) {
            walls.push_back(part.globalId);
            const auto level = building.FindLevel(part.levelGlobalId);
            names << QString::fromStdString(part.name) + (level ? QStringLiteral(" (%1)").arg(QString::fromStdString(level->name)) : QString());
        }
    }
    ParameterDialog panel(Tr("Door or Window"), host_.window);
    Prepare(panel);
    auto* kind = panel.AddChoice(QStringLiteral("kind"), Tr("Kind:"), {Tr("Door"), Tr("Window")});
    auto* wall = panel.AddChoice(QStringLiteral("wall"), Tr("Wall:"), names);
    if (const auto chosen = std::find(walls.begin(), walls.end(), id); chosen != walls.end()) {
        wall->setCurrentIndex(static_cast<int>(chosen - walls.begin()));
    }
    auto* offset = panel.AddLength(QStringLiteral("offset"), Tr("From the start of the wall:"), 1000.0, 0.0, kFar);
    auto* sill = panel.AddLength(QStringLiteral("sill"), Tr("Above the floor:"), 0.0, 0.0, 100000.0);
    auto* width = panel.AddLength(QStringLiteral("width"), Tr("Width:"), 900.0, 51.0, 100000.0);
    auto* height = panel.AddLength(QStringLiteral("height"), Tr("Height:"), 2100.0, 51.0, 100000.0);
    QObject::connect(kind, &QComboBox::currentIndexChanged, &panel, [&](int index) {
        const bool isDoor = index == 0;
        sill->setValue(isDoor ? 0.0 : 900.0);
        width->setValue(isDoor ? 900.0 : 1200.0);
        height->setValue(isDoor ? 2100.0 : 1200.0);
    });
    return Run(panel, building, id, [&](IfcDocument& made) {
        const auto type = kind->currentIndex() == 0 ? IfcElementType::Door : IfcElementType::Window;
        return BimAuthoring::AddHostedOpening(made, walls[static_cast<std::size_t>(std::max(0, wall->currentIndex()))], bim::NewPartId(made, type), bim::NewPartName(made, type),
                                              type, Meters(offset), Meters(sill), Meters(width), Meters(height));
    });
}

bool BuildingForms::AskFloor(IfcDocument& building, const std::string& level, std::string& id) {
    ParameterDialog panel(Tr("Floor, Roof or Room"), host_.window);
    Prepare(panel);
    auto* kind = panel.AddChoice(QStringLiteral("kind"), Tr("Kind:"), {Tr("Floor"), Tr("Flat roof"), Tr("Room")});
    const LevelChoice on(panel, "level", Tr("Level:"), building, level);
    QStringList ways{Tr("From corner to corner")};
    std::vector<const Sketch*> sketches;
    for (const auto& sketch : host_.sketches) {
        if (!sketch.outline.empty()) {
            sketches.push_back(&sketch);
            ways << Tr("The outline of %1").arg(sketch.name);
        }
    }
    auto* way = panel.AddChoice(QStringLiteral("way"), Tr("Where:"), ways);
    panel.SetShown(way, ways.size() > 1);
    const PlaceFields from(panel, QStringLiteral("from"), Tr("From X:"), Tr("From Y:"), {});
    const PlaceFields to(panel, QStringLiteral("to"), Tr("To X:"), Tr("To Y:"), {5.0, 4.0, 0.0});
    auto* thickness = panel.AddLength(QStringLiteral("thickness"), Tr("Thickness:"), 250.0, 11.0, 10000.0);
    auto* height = panel.AddLength(QStringLiteral("height"), Tr("Height of the room:"), 2700.0, 100.0, 100000.0);
    auto* material = panel.AddText(QStringLiteral("material"), Tr("Material:"), Tr("Concrete"));
    const auto show = [&]() {
        const bool isRoom = kind->currentIndex() == 2;
        panel.SetShown(thickness, !isRoom);
        panel.SetShown(material, !isRoom);
        panel.SetShown(height, isRoom);
        from.SetShown(panel, way->currentIndex() == 0);
        to.SetShown(panel, way->currentIndex() == 0);
    };
    QObject::connect(kind, &QComboBox::currentIndexChanged, &panel, show);
    QObject::connect(way, &QComboBox::currentIndexChanged, &panel, show);
    show();
    return Run(panel, building, id, [&](IfcDocument& made) {
        const auto type = kind->currentIndex() == 0 ? IfcElementType::Slab : kind->currentIndex() == 1 ? IfcElementType::Roof : IfcElementType::Space;
        const auto part = bim::NewPartId(made, type);
        const auto name = bim::NewPartName(made, type);
        if (const int sketch = way->currentIndex() - 1; sketch >= 0) {
            const bool isRoom = type == IfcElementType::Space;
            return BimAuthoring::AddOutline(made, part, name, on.Id(), type, sketches[static_cast<std::size_t>(sketch)]->outline, Meters(isRoom ? height : thickness),
                                            isRoom ? std::string() : TextOf(material));
        }
        const Vec3 a = from.At();
        const Vec3 b = to.At();
        const double minX = std::min(a.x, b.x);
        const double minY = std::min(a.y, b.y);
        const double maxX = std::max(a.x, b.x);
        const double maxY = std::max(a.y, b.y);
        if (type == IfcElementType::Slab) {
            return BimAuthoring::AddSlab(made, part, name, on.Id(), minX, minY, maxX, maxY, Meters(thickness), TextOf(material));
        }
        if (type == IfcElementType::Roof) {
            return BimAuthoring::AddRoof(made, part, name, on.Id(), minX, minY, maxX, maxY, Meters(thickness), TextOf(material));
        }
        return BimAuthoring::AddRoomSpace(made, part, name, on.Id(), minX, minY, maxX, maxY, Meters(height));
    });
}

bool BuildingForms::AskColumn(IfcDocument& building, const std::string& level, std::string& id) {
    ParameterDialog panel(Tr("Columns or Footings"), host_.window);
    Prepare(panel);
    auto* kind = panel.AddChoice(QStringLiteral("kind"), Tr("Kind:"), {Tr("Column"), Tr("Footing")});
    const LevelChoice on(panel, "level", Tr("Level:"), building, level);
    LevelChoice up(panel, "topLevel", Tr("Up to level:"), building, level);
    on.Box()->setCurrentIndex(std::max(0, std::min(on.Box()->currentIndex(), on.Box()->count() - 2))); // Nothing goes up from the last one.
    up.Select(on.Box()->currentIndex() + 1);
    const PlaceFields at(panel, QStringLiteral("at"), Tr("Middle X:"), Tr("Middle Y:"), {});
    auto* size = panel.AddLength(QStringLiteral("size"), Tr("Side:"), 300.0, 20.0, 20000.0);
    auto* thickness = panel.AddLength(QStringLiteral("thickness"), Tr("Thickness:"), 500.0, 20.0, 20000.0);
    auto* material = panel.AddText(QStringLiteral("material"), Tr("Material:"), Tr("Concrete"));
    auto* countX = panel.AddCount(QStringLiteral("countX"), Tr("Number along X:"), 1, 1, 100);
    auto* countY = panel.AddCount(QStringLiteral("countY"), Tr("Number along Y:"), 1, 1, 100);
    auto* spacingX = panel.AddLength(QStringLiteral("spacingX"), Tr("Distance along X:"), 6000.0, 10.0, kFar);
    auto* spacingY = panel.AddLength(QStringLiteral("spacingY"), Tr("Distance along Y:"), 6000.0, 10.0, kFar);
    const auto show = [&]() {
        const bool isColumn = kind->currentIndex() == 0;
        panel.SetShown(up.Box(), isColumn);
        panel.SetShown(thickness, !isColumn);
        panel.SetShown(spacingX, countX->value() > 1);
        panel.SetShown(spacingY, countY->value() > 1);
    };
    QObject::connect(kind, &QComboBox::currentIndexChanged, &panel, [&, show](int index) {
        size->setValue(index == 0 ? 300.0 : 1300.0);
        show();
    });
    QObject::connect(countX, &QSpinBox::valueChanged, &panel, show);
    QObject::connect(countY, &QSpinBox::valueChanged, &panel, show);
    show();
    return Run(panel, building, id, [&](IfcDocument& made) {
        auto last = Made::Failure({});
        for (int i = 0; i < countX->value(); ++i) {
            for (int j = 0; j < countY->value(); ++j) {
                const double x = at.At().x + i * Meters(spacingX);
                const double y = at.At().y + j * Meters(spacingY);
                const auto type = kind->currentIndex() == 0 ? IfcElementType::Column : IfcElementType::Footing;
                const auto part = bim::NewPartId(made, type);
                const auto name = bim::NewPartName(made, type);
                last = type == IfcElementType::Column
                           ? BimAuthoring::AddStructuralColumn(made, part, name, on.Id(), up.Id(), x, y, Meters(size), TextOf(material))
                           : BimAuthoring::AddFooting(made, part, name, on.Id(), x, y, Meters(size), Meters(size), Meters(thickness), TextOf(material));
                if (!last) {
                    return last;
                }
            }
        }
        return last;
    });
}

bool BuildingForms::AskBeam(IfcDocument& building, const std::string& level, std::string& id) {
    ParameterDialog panel(Tr("Beam"), host_.window);
    Prepare(panel);
    LevelChoice on(panel, "level", Tr("Below level:"), building, level);
    if (on.Box()->currentIndex() == 0) {
        on.Select(1);
    }
    const PlaceFields from(panel, QStringLiteral("from"), Tr("From X:"), Tr("From Y:"), {});
    const PlaceFields to(panel, QStringLiteral("to"), Tr("To X:"), Tr("To Y:"), {6.0, 0.0, 0.0});
    auto* width = panel.AddLength(QStringLiteral("width"), Tr("Width:"), 250.0, 10.0, 10000.0);
    auto* depth = panel.AddLength(QStringLiteral("depth"), Tr("Height:"), 400.0, 10.0, 10000.0);
    auto* below = panel.AddLength(QStringLiteral("below"), Tr("Top below the level:"), 250.0, -kFar, kFar);
    auto* material = panel.AddText(QStringLiteral("material"), Tr("Material:"), Tr("Concrete"));
    return Run(panel, building, id, [&](IfcDocument& made) {
        if (std::hypot(to.At().x - from.At().x, to.At().y - from.At().y) < 0.05) {
            return Made::Failure(Tr("The two ends are at the same place.").toStdString());
        }
        return BimAuthoring::AddStructuralBeam(made, bim::NewPartId(made, IfcElementType::Beam), bim::NewPartName(made, IfcElementType::Beam), on.Id(), from.At(), to.At(),
                                               Meters(width), Meters(depth), Meters(below), TextOf(material));
    });
}

bool BuildingForms::AskStair(IfcDocument& building, const std::string& level, std::string& id) {
    ParameterDialog panel(Tr("Stair"), host_.window);
    Prepare(panel);
    const LevelChoice on(panel, "level", Tr("From level:"), building, level);
    LevelChoice up(panel, "topLevel", Tr("Up to level:"), building, level);
    on.Box()->setCurrentIndex(std::max(0, std::min(on.Box()->currentIndex(), on.Box()->count() - 2))); // Nothing goes up from the last one.
    up.Select(on.Box()->currentIndex() + 1);
    const PlaceFields at(panel, QStringLiteral("at"), Tr("Corner X:"), Tr("Corner Y:"), {});
    auto* width = panel.AddLength(QStringLiteral("width"), Tr("Width:"), 1200.0, 300.0, 20000.0);
    auto* run = panel.AddLength(QStringLiteral("run"), Tr("Length seen from above:"), 4760.0, 300.0, 100000.0);
    auto* steps = panel.AddCount(QStringLiteral("steps"), Tr("Steps:"), 17, 2, 200);
    auto* material = panel.AddText(QStringLiteral("material"), Tr("Material:"), Tr("Concrete"));
    return Run(panel, building, id, [&](IfcDocument& made) {
        return BimAuthoring::AddStair(made, bim::NewPartId(made, IfcElementType::Stair), bim::NewPartName(made, IfcElementType::Stair), on.Id(), up.Id(), at.At().x, at.At().y,
                                      Meters(width), Meters(run), steps->value(), TextOf(material));
    });
}

bool BuildingForms::AskDuct(IfcDocument& building, const std::string& level, std::string& id) {
    ParameterDialog panel(Tr("Duct or Pipe"), host_.window);
    Prepare(panel);
    auto* kind = panel.AddChoice(QStringLiteral("kind"), Tr("Kind:"), {Tr("Duct"), Tr("Pipe")});
    const LevelChoice on(panel, "level", Tr("Level:"), building, level);
    const PlaceFields from(panel, QStringLiteral("from"), Tr("From X:"), Tr("From Y:"), {});
    const PlaceFields to(panel, QStringLiteral("to"), Tr("To X:"), Tr("To Y:"), {5.0, 0.0, 0.0});
    auto* above = panel.AddLength(QStringLiteral("above"), Tr("Middle above the floor:"), 2500.0, -kFar, kFar);
    auto* width = panel.AddLength(QStringLiteral("width"), Tr("Width:"), 400.0, 5.0, 10000.0);
    auto* height = panel.AddLength(QStringLiteral("height"), Tr("Height:"), 250.0, 5.0, 10000.0);
    auto* material = panel.AddText(QStringLiteral("material"), Tr("Material:"), Tr("Galvanized steel"));
    QObject::connect(kind, &QComboBox::currentIndexChanged, &panel, [&](int index) {
        width->setValue(index == 0 ? 400.0 : 60.0);
        height->setValue(index == 0 ? 250.0 : 60.0);
        material->setText(index == 0 ? Tr("Galvanized steel") : Tr("Copper"));
    });
    return Run(panel, building, id, [&](IfcDocument& made) {
        const auto type = kind->currentIndex() == 0 ? IfcElementType::Duct : IfcElementType::Pipe;
        const auto floor = made.FindLevel(on.Id());
        const double z = (floor ? floor->elevationMeters : 0.0) + Meters(above);
        const Vec3 a{from.At().x, from.At().y, z};
        const Vec3 b{to.At().x, to.At().y, z};
        const auto run = BimAuthoring::AddMepRun(made, bim::NewPartId(made, type), on.Id(), type, {a, b}, Meters(width), Meters(height), TextOf(material));
        return run && !run.value.empty() ? Made::Success(run.value.front()) : Made::Failure(run.error);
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
