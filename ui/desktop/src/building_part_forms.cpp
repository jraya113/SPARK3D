// The panels of the Building tab that add parts.
#include "building_forms.hpp"

#include "building_clicks.hpp"
#include "building_fields.hpp"
#include "building_type_fields.hpp"
#include "spark3d/bim/authoring.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/rooms.hpp"

#include <QComboBox>
#include <QLineEdit>
#include <QSpinBox>

#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

using bim::BimAuthoring;
using bim::IfcDocument;
using bim::IfcElementType;
using bim::Vec3;
using Made = bim::Result<std::string>;

namespace {

/// How the user says where a part goes: by clicks in the view, when there is one, by typed places, or along a sketch
class WayChoice {
public:
    WayChoice(ParameterDialog& panel, BuildingClicks& clicks, const QString& typed, const QStringList& sketches = {}) : clicks_(clicks) {
        QStringList ways;
        if (clicks.HasView()) {
            ways << BuildingForms::Tr("By clicking in the view");
        }
        ways << typed;
        box_ = panel.AddChoice(QStringLiteral("way"), BuildingForms::Tr("Where:"), ways + sketches);
        panel.SetShown(box_, box_->count() > 1);
    }
    [[nodiscard]] bool IsClicked() const { return clicks_.HasView() && box_->currentIndex() == 0; }
    [[nodiscard]] bool IsTyped() const { return Sketch() == -1; }
    /// The number of the sketch. Below 0 for none
    [[nodiscard]] int Sketch() const { return box_->currentIndex() - (clicks_.HasView() ? 2 : 1); }
    [[nodiscard]] QComboBox* Box() const { return box_; }
    /// Calls `show` now and after each other choice.
    void OnChoice(ParameterDialog& panel, std::function<void()> show) const {
        const auto all = [this, &panel, show = std::move(show)]() {
            show();
            if (!IsClicked()) {
                panel.SetHint({});
            }
            clicks_.SetOn(IsClicked());
        };
        QObject::connect(box_, &QComboBox::currentIndexChanged, &panel, all);
        all();
    }

private:
    BuildingClicks& clicks_;
    QComboBox* box_ = nullptr;
};

/// The length that the next clicked line gets
ValueBox* AddNextLength(ParameterDialog& panel, BuildingClicks& clicks) {
    auto* box = panel.AddLength(QStringLiteral("nextLength"), BuildingForms::Tr("Next length (0 is free):"), 0.0, 0.0, kFar);
    clicks.SetLength([box]() { return Meters(box); });
    return box;
}

/// Shows the size and the material only while no type says them.
void HideWithType(ParameterDialog& panel, TypeFields& type, IfcElementType kind, std::vector<QWidget*> replaced) {
    const auto show = [&panel, &type, replaced = std::move(replaced)]() {
        for (auto* each : replaced) {
            panel.SetShown(each, !type.IsChosen());
        }
    };
    QObject::connect(type.Box(), &QComboBox::currentIndexChanged, &panel, show);
    type.SetKind(kind);
}

Made NothingClicked() {
    return Made::Failure(BuildingForms::Tr("Click in the view first.").toStdString());
}

} // namespace

bool BuildingForms::AskWall(IfcDocument& building, const std::string& level, std::string& id) {
    ParameterDialog panel(Tr("Wall"), host_.window);
    Prepare(panel);
    const LevelChoice on(panel, "level", Tr("Level:"), building, level);
    QStringList names;
    std::vector<const Sketch*> sketches;
    for (const auto& sketch : host_.sketches) {
        if (!sketch.lines.empty()) {
            sketches.push_back(&sketch);
            names << Tr("Along the lines of %1").arg(sketch.name);
        }
    }
    BuildingClicks clicks(host_.view, BuildingClicks::Kind::Chains, panel.Unit());
    const WayChoice way(panel, clicks, Tr("Between two points"), names);
    auto* next = AddNextLength(panel, clicks);
    const PlaceFields from(panel, QStringLiteral("from"), Tr("From X:"), Tr("From Y:"), {});
    const PlaceFields to(panel, QStringLiteral("to"), Tr("To X:"), Tr("To Y:"), {5.0, 0.0, 0.0});
    TypeFields type(panel, building, Tr("By size and material"));
    auto* thickness = panel.AddLength(QStringLiteral("thickness"), Tr("Thickness:"), 200.0, 11.0, 5000.0);
    auto* height = panel.AddLength(QStringLiteral("height"), Tr("Height:"), 2800.0, 101.0, 100000.0);
    const TopFields top(panel, building, {});
    auto* material = AddMaterial(panel, QStringLiteral("material"), Tr("Material:"), Tr("Masonry"));
    HideWithType(panel, type, IfcElementType::Wall, {thickness, material});
    way.OnChoice(panel, [&]() {
        panel.SetShown(next, way.IsClicked());
        from.SetShown(panel, way.IsTyped());
        to.SetShown(panel, way.IsTyped());
    });
    const auto linesOf = [&]() {
        std::vector<Line> lines;
        for (const auto& line : clicks.Lines()) {
            for (std::size_t i = 1; i < line.size(); ++i) {
                lines.push_back({line[i - 1], line[i]});
            }
        }
        return lines;
    };
    return Run(
        panel, building, id,
        [&](IfcDocument& made) {
            const auto lines = way.IsClicked() ? linesOf() : way.IsTyped() ? std::vector<Line>{{from.At(), to.At()}} : sketches[static_cast<std::size_t>(way.Sketch())]->lines;
            auto last = way.IsClicked() ? NothingClicked() : Made::Failure(Tr("This sketch has no lines that lie flat.").toStdString());
            std::vector<std::string> ids;
            for (const auto& line : lines) {
                last = BimAuthoring::AddWallBetween(made, bim::NewPartId(made, IfcElementType::Wall), bim::NewPartName(made, IfcElementType::Wall), on.Id(), line.from,
                                                    line.to, type.Width(Meters(thickness)), Meters(height), type.Material(TextOf(material)));
                last = last ? top.Apply(made, last.value) : last;
                if (!last) {
                    break;
                }
                ids.push_back(last.value);
            }
            return type.Apply(made, ids, last);
        },
        &clicks, [&]() { return on.Id(); });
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
    BuildingClicks clicks(host_.view, BuildingClicks::Kind::Walls, panel.Unit());
    const WayChoice way(panel, clicks, Tr("At a distance in a wall"));
    auto* wall = panel.AddChoice(QStringLiteral("wall"), Tr("Wall:"), names);
    if (const auto chosen = std::find(walls.begin(), walls.end(), id); chosen != walls.end()) {
        wall->setCurrentIndex(static_cast<int>(chosen - walls.begin()));
    }
    auto* offset = panel.AddLength(QStringLiteral("offset"), Tr("From the start of the wall:"), 1000.0, 0.0, kFar);
    auto* sill = panel.AddLength(QStringLiteral("sill"), Tr("Above the floor:"), 0.0, 0.0, 100000.0);
    TypeFields types(panel, building, Tr("By size"));
    auto* width = panel.AddLength(QStringLiteral("width"), Tr("Width:"), 900.0, 51.0, 100000.0);
    auto* height = panel.AddLength(QStringLiteral("height"), Tr("Height:"), 2100.0, 51.0, 100000.0);
    HideWithType(panel, types, IfcElementType::Door, {width, height});
    QObject::connect(kind, &QComboBox::currentIndexChanged, &panel, [&](int index) {
        const bool isDoor = index == 0;
        types.SetKind(isDoor ? IfcElementType::Door : IfcElementType::Window);
        sill->setValue(isDoor ? 0.0 : 900.0);
        width->setValue(isDoor ? 900.0 : 1200.0);
        height->setValue(isDoor ? 2100.0 : 1200.0);
    });
    way.OnChoice(panel, [&]() {
        panel.SetShown(wall, way.IsTyped());
        panel.SetShown(offset, way.IsTyped());
    });
    return Run(
        panel, building, id,
        [&](IfcDocument& made) {
            const auto type = kind->currentIndex() == 0 ? IfcElementType::Door : IfcElementType::Window;
            const double wide = types.Width(Meters(width));
            std::vector<std::string> ids;
            const auto put = [&](const std::string& into, double start) {
                return BimAuthoring::AddHostedOpening(made, into, bim::NewPartId(made, type), bim::NewPartName(made, type), type, start, Meters(sill), wide, types.Height(Meters(height)));
            };
            if (way.IsTyped()) {
                const auto only = put(walls[static_cast<std::size_t>(std::max(0, wall->currentIndex()))], Meters(offset));
                return types.Apply(made, {only.value}, only);
            }
            auto last = NothingClicked();
            for (const auto& place : clicks.Walls()) {
                const auto line = bim::FormOf(*made.FindElement(place.wall))->line;
                const double room = std::hypot(line[1].x - line[0].x, line[1].y - line[0].y) - wide;
                last = put(place.wall, std::clamp(place.along - wide / 2.0, 0.0, std::max(0.0, room)));
                if (!last) {
                    break;
                }
                ids.push_back(last.value);
            }
            return types.Apply(made, ids, last);
        },
        &clicks);
}

bool BuildingForms::AskFloor(IfcDocument& building, const std::string& level, std::string& id) {
    ParameterDialog panel(Tr("Floor, Roof or Room"), host_.window);
    Prepare(panel);
    auto* kind = panel.AddChoice(QStringLiteral("kind"), Tr("Kind:"), {Tr("Floor"), Tr("Flat roof"), Tr("Room"), Tr("Room between walls")});
    const LevelChoice on(panel, "level", Tr("Level:"), building, level);
    QStringList names;
    std::vector<const Sketch*> sketches;
    for (const auto& sketch : host_.sketches) {
        if (!sketch.outline.empty()) {
            sketches.push_back(&sketch);
            names << Tr("The outline of %1").arg(sketch.name);
        }
    }
    BuildingClicks clicks(host_.view, BuildingClicks::Kind::Outlines, panel.Unit());
    const WayChoice way(panel, clicks, Tr("From corner to corner"), names);
    auto* next = AddNextLength(panel, clicks);
    const PlaceFields from(panel, QStringLiteral("from"), Tr("From X:"), Tr("From Y:"), {});
    const PlaceFields to(panel, QStringLiteral("to"), Tr("To X:"), Tr("To Y:"), {5.0, 4.0, 0.0});
    TypeFields types(panel, building, Tr("By size and material"));
    types.SetKind(IfcElementType::Slab);
    auto* thickness = panel.AddLength(QStringLiteral("thickness"), Tr("Thickness:"), 250.0, 11.0, 10000.0);
    auto* height = panel.AddLength(QStringLiteral("height"), Tr("Height of the room:"), 2700.0, 100.0, 100000.0);
    auto* material = AddMaterial(panel, QStringLiteral("material"), Tr("Material:"), Tr("Concrete"));
    const auto show = [&]() {
        const bool isRoom = kind->currentIndex() >= 2;
        const bool isInWalls = kind->currentIndex() == 3; // A single place says which walls.
        clicks.SetKind(isInWalls ? BuildingClicks::Kind::Points : BuildingClicks::Kind::Outlines);
        panel.SetShown(thickness, !isRoom && !types.IsChosen());
        panel.SetShown(material, !isRoom && !types.IsChosen());
        panel.SetShown(height, isRoom);
        panel.SetShown(next, way.IsClicked() && !isInWalls);
        from.SetShown(panel, way.IsTyped() || (isInWalls && !way.IsClicked()));
        to.SetShown(panel, way.IsTyped() && !isInWalls);
        panel.SetLabel(from.x, isInWalls ? Tr("Place in the room X:") : Tr("From X:"));
        panel.SetLabel(from.y, isInWalls ? Tr("Place in the room Y:") : Tr("From Y:"));
    };
    QObject::connect(types.Box(), &QComboBox::currentIndexChanged, &panel, show);
    QObject::connect(kind, &QComboBox::currentIndexChanged, &panel, [&](int index) {
        types.SetKind(index == 0 ? IfcElementType::Slab : index == 1 ? IfcElementType::Roof : IfcElementType::Space);
        show();
    });
    way.OnChoice(panel, show);
    const auto make = [&](IfcDocument& made) {
        const auto type = kind->currentIndex() == 0 ? IfcElementType::Slab : kind->currentIndex() == 1 ? IfcElementType::Roof : IfcElementType::Space;
        if (kind->currentIndex() == 3) {
            auto last = NothingClicked();
            for (const auto& place : way.IsClicked() ? clicks.Points() : std::vector{from.At()}) {
                last = bim::AddRoomAround(made, bim::NewPartId(made, type), bim::NewPartName(made, type), on.Id(), place, Meters(height));
                if (!last) {
                    break;
                }
            }
            return last;
        }
        const auto part = bim::NewPartId(made, type);
        const auto name = bim::NewPartName(made, type);
        const double thick = types.Width(Meters(thickness));
        const auto of = types.Material(TextOf(material));
        if (!way.IsTyped()) {
            const bool isRoom = type == IfcElementType::Space;
            const auto outline = way.IsClicked() ? clicks.Lines() : sketches[static_cast<std::size_t>(way.Sketch())]->outline;
            return outline.empty() ? NothingClicked()
                                   : BimAuthoring::AddOutline(made, part, name, on.Id(), type, outline, isRoom ? Meters(height) : thick, isRoom ? std::string() : of);
        }
        const Vec3 a = from.At();
        const Vec3 b = to.At();
        const double minX = std::min(a.x, b.x);
        const double minY = std::min(a.y, b.y);
        const double maxX = std::max(a.x, b.x);
        const double maxY = std::max(a.y, b.y);
        if (type == IfcElementType::Slab) {
            return BimAuthoring::AddSlab(made, part, name, on.Id(), minX, minY, maxX, maxY, thick, of);
        }
        if (type == IfcElementType::Roof) {
            return BimAuthoring::AddRoof(made, part, name, on.Id(), minX, minY, maxX, maxY, thick, of);
        }
        return BimAuthoring::AddRoomSpace(made, part, name, on.Id(), minX, minY, maxX, maxY, Meters(height));
    };
    const auto makeTyped = [&](IfcDocument& made) {
        const auto last = make(made);
        return types.Apply(made, {last.value}, last);
    };
    return Run(panel, building, id, makeTyped, &clicks, [&]() { return on.Id(); });
}

bool BuildingForms::AskColumn(IfcDocument& building, const std::string& level, std::string& id) {
    ParameterDialog panel(Tr("Columns or Footings"), host_.window);
    Prepare(panel);
    auto* kind = panel.AddChoice(QStringLiteral("kind"), Tr("Kind:"), {Tr("Column"), Tr("Footing")});
    const LevelChoice on(panel, "level", Tr("Level:"), building, level);
    LevelChoice up(panel, "topLevel", Tr("Up to level:"), building, level);
    on.Box()->setCurrentIndex(std::max(0, std::min(on.Box()->currentIndex(), on.Box()->count() - 2))); // Nothing goes up from the last one.
    up.Select(on.Box()->currentIndex() + 1);
    BuildingClicks clicks(host_.view, BuildingClicks::Kind::Points, panel.Unit());
    const WayChoice way(panel, clicks, Tr("Typed"));
    const PlaceFields at(panel, QStringLiteral("at"), Tr("Middle X:"), Tr("Middle Y:"), {});
    TypeFields types(panel, building, Tr("By size and material"));
    auto* size = panel.AddLength(QStringLiteral("size"), Tr("Side:"), 300.0, 20.0, 20000.0);
    auto* thickness = panel.AddLength(QStringLiteral("thickness"), Tr("Thickness:"), 500.0, 20.0, 20000.0);
    auto* material = AddMaterial(panel, QStringLiteral("material"), Tr("Material:"), Tr("Concrete"));
    HideWithType(panel, types, IfcElementType::Column, {size, material});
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
        types.SetKind(index == 0 ? IfcElementType::Column : IfcElementType::Footing);
        show();
    });
    QObject::connect(countX, &QSpinBox::valueChanged, &panel, show);
    QObject::connect(countY, &QSpinBox::valueChanged, &panel, show);
    way.OnChoice(panel, [&]() {
        at.SetShown(panel, way.IsTyped());
        show();
    });
    const auto put = [&](IfcDocument& made, double x, double y) {
        const auto type = kind->currentIndex() == 0 ? IfcElementType::Column : IfcElementType::Footing;
        const auto part = bim::NewPartId(made, type);
        const auto name = bim::NewPartName(made, type);
        const double side = types.Width(Meters(size));
        const auto of = types.Material(TextOf(material));
        return type == IfcElementType::Column ? BimAuthoring::AddStructuralColumn(made, part, name, on.Id(), up.Id(), x, y, side, of)
                                              : BimAuthoring::AddFooting(made, part, name, on.Id(), x, y, side, side, Meters(thickness), of);
    };
    const auto make = [&](IfcDocument& made) {
        auto last = NothingClicked();
        std::vector<std::string> ids;
        for (const auto& first : way.IsClicked() ? clicks.Points() : std::vector{at.At()}) {
            for (int i = 0; i < countX->value() * countY->value(); ++i) {
                last = put(made, first.x + (i / countY->value()) * Meters(spacingX), first.y + (i % countY->value()) * Meters(spacingY));
                if (!last) {
                    return last;
                }
                ids.push_back(last.value);
            }
        }
        return types.Apply(made, ids, last);
    };
    return Run(panel, building, id, make, &clicks, [&]() { return on.Id(); });
}

bool BuildingForms::AskBeam(IfcDocument& building, const std::string& level, std::string& id) {
    ParameterDialog panel(Tr("Beam"), host_.window);
    Prepare(panel);
    LevelChoice on(panel, "level", Tr("Below level:"), building, level);
    if (on.Box()->currentIndex() == 0) {
        on.Select(1);
    }
    BuildingClicks clicks(host_.view, BuildingClicks::Kind::Pairs, panel.Unit());
    const WayChoice way(panel, clicks, Tr("Between two points"));
    auto* next = AddNextLength(panel, clicks);
    const PlaceFields from(panel, QStringLiteral("from"), Tr("From X:"), Tr("From Y:"), {});
    const PlaceFields to(panel, QStringLiteral("to"), Tr("To X:"), Tr("To Y:"), {6.0, 0.0, 0.0});
    TypeFields type(panel, building, Tr("By size and material"));
    auto* width = panel.AddLength(QStringLiteral("width"), Tr("Width:"), 250.0, 10.0, 10000.0);
    auto* depth = panel.AddLength(QStringLiteral("depth"), Tr("Height:"), 400.0, 10.0, 10000.0);
    auto* below = panel.AddLength(QStringLiteral("below"), Tr("Top below the level:"), 250.0, -kFar, kFar);
    auto* material = AddMaterial(panel, QStringLiteral("material"), Tr("Material:"), Tr("Concrete"));
    way.OnChoice(panel, [&]() {
        panel.SetShown(next, way.IsClicked());
        from.SetShown(panel, way.IsTyped());
        to.SetShown(panel, way.IsTyped());
    });
    HideWithType(panel, type, IfcElementType::Beam, {width, depth, material});
    // Beams are drawn in the plan of the level they stand on, where the columns and walls below them are.
    const auto plan = [&]() {
        const int above = on.Box()->currentIndex();
        return above > 0 ? building.Levels()[static_cast<std::size_t>(above - 1)].globalId : on.Id();
    };
    const auto make = [&](IfcDocument& made) {
        auto last = NothingClicked();
        std::vector<std::string> ids;
        for (const auto& line : way.IsClicked() ? clicks.Lines() : std::vector<std::vector<Vec3>>{{from.At(), to.At()}}) {
            if (std::hypot(line[1].x - line[0].x, line[1].y - line[0].y) < 0.05) {
                return Made::Failure(Tr("The two ends are at the same place.").toStdString());
            }
            last = BimAuthoring::AddStructuralBeam(made, bim::NewPartId(made, IfcElementType::Beam), bim::NewPartName(made, IfcElementType::Beam), on.Id(), line[0], line[1],
                                                   type.Width(Meters(width)), type.Height(Meters(depth)), Meters(below), type.Material(TextOf(material)));
            if (!last) {
                break;
            }
            ids.push_back(last.value);
        }
        return type.Apply(made, ids, last);
    };
    return Run(panel, building, id, make, &clicks, plan);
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
    auto* material = AddMaterial(panel, QStringLiteral("material"), Tr("Material:"), Tr("Concrete"));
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
    BuildingClicks clicks(host_.view, BuildingClicks::Kind::Chains, panel.Unit());
    const WayChoice way(panel, clicks, Tr("Between two points"));
    auto* next = AddNextLength(panel, clicks);
    const PlaceFields from(panel, QStringLiteral("from"), Tr("From X:"), Tr("From Y:"), {});
    const PlaceFields to(panel, QStringLiteral("to"), Tr("To X:"), Tr("To Y:"), {5.0, 0.0, 0.0});
    auto* above = panel.AddLength(QStringLiteral("above"), Tr("Middle above the floor:"), 2500.0, -kFar, kFar);
    TypeFields types(panel, building, Tr("By size and material"));
    auto* width = panel.AddLength(QStringLiteral("width"), Tr("Width:"), 400.0, 5.0, 10000.0);
    auto* height = panel.AddLength(QStringLiteral("height"), Tr("Height:"), 250.0, 5.0, 10000.0);
    auto* material = AddMaterial(panel, QStringLiteral("material"), Tr("Material:"), Tr("Galvanized steel"));
    QObject::connect(kind, &QComboBox::currentIndexChanged, &panel, [&](int index) {
        width->setValue(index == 0 ? 400.0 : 60.0);
        height->setValue(index == 0 ? 250.0 : 60.0);
        material->setText(index == 0 ? Tr("Galvanized steel") : Tr("Copper"));
        types.SetKind(index == 0 ? IfcElementType::Duct : IfcElementType::Pipe);
    });
    HideWithType(panel, types, IfcElementType::Duct, {width, height, material});
    way.OnChoice(panel, [&]() {
        panel.SetShown(next, way.IsClicked());
        from.SetShown(panel, way.IsTyped());
        to.SetShown(panel, way.IsTyped());
    });
    const auto make = [&](IfcDocument& made) {
        const auto type = kind->currentIndex() == 0 ? IfcElementType::Duct : IfcElementType::Pipe;
        const auto floor = made.FindLevel(on.Id());
        const double z = (floor ? floor->elevationMeters : 0.0) + Meters(above);
        auto last = NothingClicked();
        std::vector<std::string> ids;
        for (auto line : way.IsClicked() ? clicks.Lines() : std::vector<std::vector<Vec3>>{{from.At(), to.At()}}) {
            for (auto& point : line) {
                point.z = z;
            }
            const auto run = BimAuthoring::AddMepRun(made, bim::NewPartId(made, type), on.Id(), type, line, types.Width(Meters(width)), types.Height(Meters(height)), types.Material(TextOf(material)));
            if (!run || run.value.empty()) {
                return Made::Failure(run.error);
            }
            last = Made::Success(run.value.front());
            ids.insert(ids.end(), run.value.begin(), run.value.end());
        }
        return types.Apply(made, ids, last);
    };
    return Run(panel, building, id, make, &clicks, [&]() { return on.Id(); });
}

} // namespace spark3d::ui::desktop
