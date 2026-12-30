// The panels of the Building tab that add parts.
#include "building_forms.hpp"

#include "building_fields.hpp"
#include "spark3d/bim/authoring.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/part_form.hpp"

#include <QComboBox>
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

} // namespace spark3d::ui::desktop
