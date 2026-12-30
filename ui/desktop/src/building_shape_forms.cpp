// The panels of the Building tab for sloped roofs, stairs, ramps, railings and glass walls.
#include "building_forms.hpp"

#include "building_shape_fields.hpp"
#include "building_way_fields.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/roofs.hpp"
#include "spark3d/bim/stairs.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QSpinBox>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

using bim::IfcDocument;
using bim::IfcElementType;
using bim::PartForm;
using bim::Vec3;
using Made = bim::Result<std::string>;

namespace {

QString Tr(const char* text) {
    return BuildingForms::Tr(text);
}

/// The kinds of roof in the order of bim::RoofKind
QStringList RoofKinds() {
    return {Tr("Hip roof"), Tr("Gable roof"), Tr("Shed roof")};
}

/// The upper edge of the walls on a level, above that level
double WallTop(const IfcDocument& building, const std::string& level) {
    const auto base = building.FindLevel(level);
    double top = 0.0;
    for (const auto& part : building.Elements()) {
        if (part.type == IfcElementType::Wall && part.levelGlobalId == level && part.form && !part.form->line.empty()) {
            top = std::max(top, part.form->line.front().z + part.form->height - (base ? base->elevationMeters : 0.0));
        }
    }
    return top;
}

struct RailingFields {
    explicit RailingFields(ParameterDialog& panel, const bim::RailingSizes& old = {})
        : height(panel.AddLength(QStringLiteral("railingHeight"), Tr("Height of the railing:"), old.height * kMm, 100.0, 10000.0)),
          between(panel.AddLength(QStringLiteral("postDistance"), Tr("From post to post:"), old.between * kMm, 100.0, 10000.0)),
          bars(panel.AddLength(QStringLiteral("barDistance"), Tr("From bar to bar (0 without bars):"), old.bars * kMm, 0.0, 10000.0)),
          post(panel.AddLength(QStringLiteral("post"), Tr("Width of the posts:"), old.post * kMm, 5.0, 1000.0)) {}
    [[nodiscard]] bim::RailingSizes Sizes() const { return {Meters(height), Meters(post), Meters(between), Meters(bars)}; }
    void SetShown(ParameterDialog& panel, bool shown) const {
        for (auto* box : {height, between, bars, post}) {
            panel.SetShown(box, shown);
        }
    }

    ValueBox* height;
    ValueBox* between;
    ValueBox* bars;
    ValueBox* post;
};

/// Moves the part to where the fields say its lowest corner is
bim::Result<bool> MoveTo(IfcDocument& made, const std::string& id, const PlaceFields& at, const ValueBox* z, const Vec3& old) {
    const auto by = [](const ValueBox* box, double before) { return std::abs(Meters(box) - before) > 1e-6 ? Meters(box) - before : 0.0; };
    const Vec3 way{by(at.x, old.x), by(at.y, old.y), by(z, old.z)};
    return way == Vec3{} ? bim::Result<bool>::Success(true) : bim::MovePart(made, id, way);
}

/// Changes `field` when the user changed what is in the box
void Take(double& field, const ValueBox* box) {
    field = std::abs(Meters(box) - field) > 1e-6 ? Meters(box) : field;
}

/// The slope of the sides that have one
double SlopeOf(const PartForm& roof) {
    const auto side = std::find_if(roof.slopes.begin(), roof.slopes.end(), [](double each) { return each < 90.0; });
    return side == roof.slopes.end() ? 30.0 : *side;
}

using FormChange = std::function<void(PartForm&)>;

FormChange RoofFields(ParameterDialog& panel, const PartForm& old) {
    auto* kind = panel.AddChoice(QStringLiteral("roofKind"), Tr("Shape:"), QStringList{Tr("As it is")} + RoofKinds());
    auto* slope = panel.AddAngle(QStringLiteral("slope"), Tr("Slope:"), SlopeOf(old), 1.0, 89.0);
    auto* thickness = panel.AddLength(QStringLiteral("sizeZ"), Tr("Thickness:"), old.height * kMm, 1.0, kFar);
    return [=, before = SlopeOf(old)](PartForm& form) {
        Take(form.height, thickness);
        if (kind->currentIndex() > 0) {
            form.slopes = bim::SlopesFor(form.outline.front(), static_cast<bim::RoofKind>(kind->currentIndex() - 1), slope->value());
        } else if (std::abs(slope->value() - before) > 1e-6) {
            for (auto& each : form.slopes) {
                each = each < 90.0 ? slope->value() : each;
            }
        }
    };
}

FormChange ClimbFields(ParameterDialog& panel, IfcElementType type, const PartForm& old) {
    const bool hasSteps = type == IfcElementType::Stair;
    auto* width = panel.AddLength(QStringLiteral("width"), Tr("Width:"), old.width * kMm, 100.0, 20000.0);
    auto* steps = hasSteps ? panel.AddCount(QStringLiteral("steps"), Tr("Steps:"), old.steps, 2, 200) : nullptr;
    auto* rise = panel.AddLength(QStringLiteral("height"), hasSteps ? Tr("From floor to floor:") : Tr("Rise:"), old.height * kMm, 10.0, 100000.0);
    auto* slab = panel.AddLength(QStringLiteral("slab"), Tr("Thickness of the slab:"), old.frame * kMm, 10.0, 5000.0);
    return [=](PartForm& form) {
        Take(form.width, width);
        Take(form.height, rise);
        Take(form.frame, slab);
        form.steps = steps ? steps->value() : 0;
    };
}

FormChange RailingEdit(ParameterDialog& panel, const PartForm& old, double below) {
    const RailingFields fields(panel, {old.height - below, old.frame, old.across, old.up});
    return [=](PartForm& form) {
        double height = form.height - below;
        Take(height, fields.height);
        form.height = height + below;
        Take(form.frame, fields.post);
        form.width = form.frame;
        Take(form.across, fields.between);
        Take(form.up, fields.bars);
    };
}

struct PaneFields {
    PaneFields(ParameterDialog& panel, const bim::GlassWallSizes& old)
        : depth(panel.AddLength(QStringLiteral("width"), Tr("Depth of the frames:"), old.depth * kMm, 12.0, 5000.0)),
          frame(panel.AddLength(QStringLiteral("frame"), Tr("Width of the frames:"), old.frame * kMm, 5.0, 1000.0)),
          paneWidth(panel.AddLength(QStringLiteral("paneWidth"), Tr("Panes no wider than:"), old.paneWidth * kMm, 50.0, 100000.0)),
          paneHeight(panel.AddLength(QStringLiteral("paneHeight"), Tr("Panes no higher than:"), old.paneHeight * kMm, 50.0, 100000.0)) {}

    ValueBox* depth;
    ValueBox* frame;
    ValueBox* paneWidth;
    ValueBox* paneHeight;
};

FormChange GlassFields(ParameterDialog& panel, const PartForm& old) {
    const PlaceFields from(panel, QStringLiteral("from"), Tr("From X:"), Tr("From Y:"), old.line.front());
    const PlaceFields to(panel, QStringLiteral("to"), Tr("To X:"), Tr("To Y:"), old.line.back());
    auto* height = panel.AddLength(QStringLiteral("height"), Tr("Height:"), old.height * kMm, 100.0, 100000.0);
    const PaneFields panes(panel, {old.height, old.width, old.frame, old.across, old.up});
    return [=](PartForm& form) {
        Take(form.line.front().x, from.x);
        Take(form.line.front().y, from.y);
        Take(form.line.back().x, to.x);
        Take(form.line.back().y, to.y);
        Take(form.height, height);
        Take(form.width, panes.depth);
        Take(form.frame, panes.frame);
        Take(form.across, panes.paneWidth);
        Take(form.up, panes.paneHeight);
    };
}

} // namespace

std::function<bim::Result<bool>(IfcDocument&)> SpecialFields(ParameterDialog& panel, const IfcDocument& building, const bim::IfcElement& part) {
    if (!part.form) {
        return {};
    }
    const PartForm& old = *part.form;
    FormChange change;
    bool moves = true;
    switch (part.type) {
    case IfcElementType::Roof:
        change = old.slopes.empty() ? FormChange{} : RoofFields(panel, old);
        break;
    case IfcElementType::Stair:
    case IfcElementType::Ramp:
        change = ClimbFields(panel, part.type, old);
        break;
    case IfcElementType::Railing: {
        const auto stair = building.FindElement(part.hostGlobalId);
        const auto sizes = stair ? bim::StairSizesOf(*stair) : std::nullopt;
        change = RailingEdit(panel, old, sizes ? sizes->riser : 0.0);
        moves = !sizes; // It stays at its stair.
        break;
    }
    case IfcElementType::CurtainWall:
        change = GlassFields(panel, old);
        moves = false; // It has its ends.
        break;
    default:
        break;
    }
    if (!change) {
        return {};
    }
    const PlaceFields at(panel, QStringLiteral("at"), Tr("Lowest X:"), Tr("Lowest Y:"), part.bounds.min);
    auto* z = panel.AddLength(QStringLiteral("atZ"), Tr("Bottom:"), part.bounds.min.z * kMm, -kFar, kFar);
    at.SetShown(panel, moves);
    panel.SetShown(z, moves);
    return [=, id = part.globalId, box = part.bounds](IfcDocument& made) {
        if (const auto moved = MoveTo(made, id, at, z, box.min); !moved) {
            return moved;
        }
        auto form = *made.FindElement(id)->form;
        const auto before = form;
        change(form);
        if (form == before) {
            return bim::Result<bool>::Success(true);
        }
        auto done = bim::ChangeForm(made, id, form);
        if (auto stair = made.FindElement(id); done && stair->type == IfcElementType::Stair) {
            stair->properties["StepCount"] = std::to_string(form.steps);
            made.UpdateElement(*stair);
        }
        return done;
    };
}

bool BuildingForms::AskRoof(IfcDocument& building, const std::string& level, std::string& id) {
    ParameterDialog panel(Tr("Sloped Roof"), host_.window);
    Prepare(panel);
    const LevelChoice on(panel, "level", Tr("On the walls of level:"), building, level);
    QStringList names{Tr("Over the walls of the level")};
    std::vector<const Sketch*> sketches;
    for (const auto& sketch : host_.sketches) {
        if (!sketch.outline.empty()) {
            sketches.push_back(&sketch);
            names << Tr("The outline of %1").arg(sketch.name);
        }
    }
    BuildingClicks clicks(host_.view, BuildingClicks::Kind::Outlines, panel.Unit());
    if (clicks.HasView()) {
        names << Tr("By clicking its corners in the view");
    }
    auto* way = panel.AddChoice(QStringLiteral("way"), Tr("Where:"), names);
    auto* kind = panel.AddChoice(QStringLiteral("kind"), Tr("Shape:"), RoofKinds());
    auto* slope = panel.AddAngle(QStringLiteral("slope"), Tr("Slope:"), 30.0, 1.0, 89.0);
    auto* overhang = panel.AddLength(QStringLiteral("overhang"), Tr("Overhang:"), 500.0, 0.0, 10000.0);
    TypeFields type(panel, building, Tr("By size and material"));
    auto* thickness = panel.AddLength(QStringLiteral("thickness"), Tr("Thickness:"), 250.0, 1.0, 5000.0);
    auto* material = AddMaterial(panel, QStringLiteral("material"), Tr("Material:"), Tr("Wood"));
    HideWithType(panel, type, IfcElementType::Roof, {thickness, material});
    auto* walls = panel.AddCheck(QStringLiteral("walls"), Tr("The walls go up to the roof"), true);
    const auto isClicked = [&]() { return clicks.HasView() && way->currentIndex() == way->count() - 1; };
    const auto show = [&]() {
        clicks.SetOn(isClicked());
        if (!isClicked()) {
            panel.SetHint({});
        }
    };
    QObject::connect(way, &QComboBox::currentIndexChanged, &panel, show);
    show();
    const auto make = [&](IfcDocument& made) {
        bim::SlopedRoof roof;
        if (isClicked()) {
            const auto lines = clicks.Lines();
            if (lines.empty()) {
                return NothingClicked();
            }
            roof.outline = lines.front();
        } else if (way->currentIndex() == 0) {
            roof.outline = bim::OuterEdgeOf(made, on.Id());
            if (roof.outline.empty()) {
                return Made::Failure(Tr("This level has no walls that go all around. Choose another level or draw the outline.").toStdString());
            }
        } else {
            roof.outline = sketches[static_cast<std::size_t>(way->currentIndex() - 1)]->outline.front();
        }
        roof.slopes = bim::SlopesFor(roof.outline, static_cast<bim::RoofKind>(kind->currentIndex()), slope->value());
        roof.overhang = Meters(overhang);
        roof.thickness = type.Width(Meters(thickness));
        roof.lift = WallTop(made, on.Id());
        const auto done = bim::AddSlopedRoof(made, bim::NewPartId(made, IfcElementType::Roof), bim::NewPartName(made, IfcElementType::Roof), on.Id(), roof, type.Material(TextOf(material)));
        if (done && walls->isChecked()) {
            static_cast<void>(bim::AttachWalls(made, done.value)); // A roof without walls below it is fine too.
        }
        return type.Apply(made, {done.value}, done);
    };
    return Run(panel, building, id, make, &clicks, [&]() { return on.Id(); });
}

bool BuildingForms::AskStair(IfcDocument& building, const std::string& level, std::string& id) {
    ParameterDialog panel(Tr("Stair"), host_.window);
    Prepare(panel);
    const LevelChoice on(panel, "level", Tr("From level:"), building, level);
    LevelChoice up(panel, "topLevel", Tr("Up to level:"), building, level);
    on.Box()->setCurrentIndex(std::max(0, std::min(on.Box()->currentIndex(), on.Box()->count() - 2))); // Nothing goes up from the last one.
    up.Select(on.Box()->currentIndex() + 1);
    auto* plan = panel.AddChoice(QStringLiteral("plan"), Tr("Shape:"), {Tr("Straight"), Tr("Quarter turn with a landing"), Tr("Half turn with a landing")});
    auto* side = panel.AddChoice(QStringLiteral("side"), Tr("It turns:"), {Tr("Left"), Tr("Right")});
    BuildingClicks clicks(host_.view, BuildingClicks::Kind::Pairs, panel.Unit());
    const WayChoice way(panel, clicks, Tr("Typed"));
    const PlaceFields at(panel, QStringLiteral("at"), Tr("Middle of the first step X:"), Tr("Middle of the first step Y:"), {});
    auto* angle = panel.AddAngle(QStringLiteral("angle"), Tr("Direction, counterclockwise from X:"), 0.0, -360.0, 360.0);
    auto* width = panel.AddLength(QStringLiteral("width"), Tr("Width:"), 1200.0, 300.0, 20000.0);
    const auto stepsNow = [&]() {
        const auto a = building.FindLevel(on.Id());
        const auto b = building.FindLevel(up.Id());
        return a && b && b->elevationMeters > a->elevationMeters ? std::min(200, bim::StepsFor(b->elevationMeters - a->elevationMeters)) : 17;
    };
    auto* steps = panel.AddCount(QStringLiteral("steps"), Tr("Steps:"), stepsNow(), 2, 200);
    auto* tread = panel.AddLength(QStringLiteral("tread"), Tr("Depth of a step:"), 280.0, 50.0, 2000.0);
    auto* gap = panel.AddLength(QStringLiteral("gap"), Tr("Between the flights:"), 150.0, 0.0, 200.0);
    auto* slab = panel.AddLength(QStringLiteral("slab"), Tr("Thickness of the slab:"), 150.0, 10.0, 5000.0);
    auto* material = AddMaterial(panel, QStringLiteral("material"), Tr("Material:"), Tr("Concrete"));
    auto* rails = panel.AddCheck(QStringLiteral("rails"), Tr("Railings on both sides"), false);
    const RailingFields railing(panel);
    for (auto* box : {on.Box(), up.Box()}) {
        QObject::connect(box, &QComboBox::currentIndexChanged, &panel, [&]() { steps->setValue(stepsNow()); });
    }
    const auto show = [&]() {
        panel.SetShown(side, plan->currentIndex() > 0);
        panel.SetShown(gap, plan->currentIndex() == 2);
        at.SetShown(panel, way.IsTyped());
        panel.SetShown(angle, way.IsTyped());
        railing.SetShown(panel, rails->isChecked());
    };
    QObject::connect(plan, &QComboBox::currentIndexChanged, &panel, show);
    QObject::connect(rails, &QCheckBox::toggled, &panel, show);
    way.OnChoice(panel, show);
    const auto make = [&](IfcDocument& made) {
        bim::StairWish wish;
        wish.plan = static_cast<bim::StairPlan>(plan->currentIndex());
        wish.turnsLeft = side->currentIndex() == 0;
        wish.width = Meters(width);
        wish.tread = Meters(tread);
        wish.steps = steps->value();
        wish.gap = Meters(gap);
        wish.slab = Meters(slab);
        std::vector<std::pair<Vec3, double>> places{{at.At(), angle->value()}};
        if (way.IsClicked()) { // The second click says which way the stair goes.
            places.clear();
            for (const auto& line : clicks.Lines()) {
                places.emplace_back(line[0], std::atan2(line[1].y - line[0].y, line[1].x - line[0].x) * 180.0 / std::numbers::pi);
            }
        }
        auto last = NothingClicked();
        for (const auto& [place, degrees] : places) {
            wish.start = place;
            wish.degrees = degrees;
            last = bim::AddStairs(made, bim::NewPartId(made, IfcElementType::Stair), bim::NewPartName(made, IfcElementType::Stair), on.Id(), up.Id(), wish, TextOf(material));
            if (last && rails->isChecked()) {
                if (const auto done = bim::AddRailingsTo(made, last.value, railing.Sizes(), "Steel S235"); !done) {
                    return Made::Failure(done.error);
                }
            }
            if (!last) {
                break;
            }
        }
        return last;
    };
    return Run(panel, building, id, make, &clicks, [&]() { return on.Id(); });
}

bool BuildingForms::AskRamp(IfcDocument& building, const std::string& level, std::string& id) {
    ParameterDialog panel(Tr("Ramp"), host_.window);
    Prepare(panel);
    const LevelChoice on(panel, "level", Tr("Level:"), building, level);
    BuildingClicks clicks(host_.view, BuildingClicks::Kind::Chains, panel.Unit());
    const WayChoice way(panel, clicks, Tr("Between two points"));
    auto* next = AddNextLength(panel, clicks);
    const PlaceFields from(panel, QStringLiteral("from"), Tr("From X:"), Tr("From Y:"), {});
    const PlaceFields to(panel, QStringLiteral("to"), Tr("To X:"), Tr("To Y:"), {6.0, 0.0, 0.0});
    auto* width = panel.AddLength(QStringLiteral("width"), Tr("Width:"), 1200.0, 100.0, 20000.0);
    auto* rise = panel.AddLength(QStringLiteral("rise"), Tr("Rise:"), 480.0, 10.0, 100000.0);
    auto* slab = panel.AddLength(QStringLiteral("slab"), Tr("Thickness of the slab:"), 150.0, 10.0, 5000.0);
    auto* material = AddMaterial(panel, QStringLiteral("material"), Tr("Material:"), Tr("Concrete"));
    way.OnChoice(panel, [&]() {
        panel.SetShown(next, way.IsClicked());
        from.SetShown(panel, way.IsTyped());
        to.SetShown(panel, way.IsTyped());
    });
    const auto make = [&](IfcDocument& made) {
        auto last = NothingClicked();
        for (const auto& line : way.IsClicked() ? clicks.Lines() : std::vector<std::vector<Vec3>>{{from.At(), to.At()}}) {
            last = bim::AddRamp(made, bim::NewPartId(made, IfcElementType::Ramp), bim::NewPartName(made, IfcElementType::Ramp), on.Id(), line, Meters(width), Meters(rise), Meters(slab),
                                TextOf(material));
            if (!last) {
                break;
            }
        }
        return last;
    };
    return Run(panel, building, id, make, &clicks, [&]() { return on.Id(); });
}

bool BuildingForms::AskRailing(IfcDocument& building, const std::string& level, std::string& id) {
    std::vector<std::string> stairs;
    QStringList names;
    for (const auto& part : building.Elements()) {
        if (bim::StairSizesOf(part)) {
            stairs.push_back(part.globalId);
            names << Tr("On both sides of %1").arg(QString::fromStdString(part.name));
        }
    }
    ParameterDialog panel(Tr("Railing"), host_.window);
    Prepare(panel);
    const LevelChoice on(panel, "level", Tr("Level:"), building, level);
    BuildingClicks clicks(host_.view, BuildingClicks::Kind::Chains, panel.Unit());
    const WayChoice way(panel, clicks, Tr("Between two points"), names); // The stairs take the places of the sketches.
    auto* next = AddNextLength(panel, clicks);
    const PlaceFields from(panel, QStringLiteral("from"), Tr("From X:"), Tr("From Y:"), {});
    const PlaceFields to(panel, QStringLiteral("to"), Tr("To X:"), Tr("To Y:"), {4.0, 0.0, 0.0});
    const RailingFields railing(panel);
    auto* material = AddMaterial(panel, QStringLiteral("material"), Tr("Material:"), QStringLiteral("Steel S235"));
    way.OnChoice(panel, [&]() {
        panel.SetShown(next, way.IsClicked());
        from.SetShown(panel, way.IsTyped());
        to.SetShown(panel, way.IsTyped());
    });
    const auto make = [&](IfcDocument& made) {
        if (way.Sketch() >= 0) {
            const auto both = bim::AddRailingsTo(made, stairs[static_cast<std::size_t>(way.Sketch())], railing.Sizes(), TextOf(material));
            return both ? Made::Success(both.value.back()) : Made::Failure(both.error);
        }
        auto last = NothingClicked();
        for (const auto& line : way.IsClicked() ? clicks.Lines() : std::vector<std::vector<Vec3>>{{from.At(), to.At()}}) {
            auto flat = line;
            for (auto& p : flat) {
                p.z = 0.0; // It stands on the level.
            }
            last = bim::AddRailing(made, bim::NewPartId(made, IfcElementType::Railing), bim::NewPartName(made, IfcElementType::Railing), on.Id(), flat, railing.Sizes(), TextOf(material));
            if (!last) {
                break;
            }
        }
        return last;
    };
    return Run(panel, building, id, make, &clicks, [&]() { return on.Id(); });
}

bool BuildingForms::AskGlassWall(IfcDocument& building, const std::string& level, std::string& id) {
    ParameterDialog panel(Tr("Glass Wall"), host_.window);
    Prepare(panel);
    const LevelChoice on(panel, "level", Tr("Level:"), building, level);
    BuildingClicks clicks(host_.view, BuildingClicks::Kind::Chains, panel.Unit());
    const WayChoice way(panel, clicks, Tr("Between two points"));
    auto* next = AddNextLength(panel, clicks);
    const PlaceFields from(panel, QStringLiteral("from"), Tr("From X:"), Tr("From Y:"), {});
    const PlaceFields to(panel, QStringLiteral("to"), Tr("To X:"), Tr("To Y:"), {5.0, 0.0, 0.0});
    auto* height = panel.AddLength(QStringLiteral("height"), Tr("Height:"), 2800.0, 100.0, 100000.0);
    const PaneFields panes(panel, {});
    auto* material = AddMaterial(panel, QStringLiteral("material"), Tr("Material of the frames:"), Tr("Aluminum"));
    way.OnChoice(panel, [&]() {
        panel.SetShown(next, way.IsClicked());
        from.SetShown(panel, way.IsTyped());
        to.SetShown(panel, way.IsTyped());
    });
    const auto make = [&](IfcDocument& made) {
        const bim::GlassWallSizes sizes{Meters(height), Meters(panes.depth), Meters(panes.frame), Meters(panes.paneWidth), Meters(panes.paneHeight)};
        auto last = NothingClicked();
        for (const auto& line : way.IsClicked() ? clicks.Lines() : std::vector<std::vector<Vec3>>{{from.At(), to.At()}}) {
            for (std::size_t i = 1; i < line.size(); ++i) {
                last = bim::AddGlassWall(made, bim::NewPartId(made, IfcElementType::CurtainWall), bim::NewPartName(made, IfcElementType::CurtainWall), on.Id(), line[i - 1], line[i], sizes,
                                         TextOf(material));
                if (!last) {
                    return last;
                }
            }
        }
        return last;
    };
    return Run(panel, building, id, make, &clicks, [&]() { return on.Id(); });
}

} // namespace spark3d::ui::desktop
