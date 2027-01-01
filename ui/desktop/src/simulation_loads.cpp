// The panel for a load of a study.
#include "simulation.hpp"

#include "parameter_dialog.hpp"
#include "simulation_names.hpp"
#include "simulation_panel_parts.hpp"
#include "spark3d/constants/physical_constants.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QSignalBlocker>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

using namespace detail;
using kernel::Vec3;
using simulation::LoadDirection;
using simulation::LoadKind;
using viewport::SelectionKind;

namespace {

constexpr double kLargest = 1.0e9;

struct Preset {
    double value;
    double largest;
    int decimals;
};

Preset PresetOf(LoadKind kind) {
    switch (kind) {
    case LoadKind::Force:
    case LoadKind::Bearing: return {100.0, kLargest, 3};
    case LoadKind::Pressure: return {1.0, 1.0e6, 6};
    case LoadKind::Moment: return {10.0, kLargest, 4};
    case LoadKind::Gravity: return {constants::kRoundedGravity, 1.0e6, 4};
    case LoadKind::Spin: return {1000.0, 1.0e7, 2};
    case LoadKind::Warming: return {50.0, 5000.0, 2};
    case LoadKind::Temperature: return {100.0, 5000.0, 2};
    case LoadKind::HeatFlow:
    case LoadKind::HeatSource: return {10.0, kLargest, 4};
    case LoadKind::HeatSpot: return {0.5, kLargest, 5};
    case LoadKind::Convection: return {10.0, 1.0e6, 3};
    case LoadKind::Wind: return {10.0, 1.0e4, 4};
    case LoadKind::Speed: return {4.43, 1000.0, 4};
    case LoadKind::FlowSpeed: return {1.0, 1.0e4, 5};
    case LoadKind::FlowVolume: return {10.0, 1.0e7, 5};
    case LoadKind::Fan: return {20.0, 1.0e6, 3};
    case LoadKind::FlowPressure: return {0.0, 1.0e6, 6};
    case LoadKind::Preload: return {10000.0, kLargest, 1};
    }
    return {1.0, kLargest, 3};
}

} // namespace

bool Simulation::LoadPanel(const Study& study, simulation::Load& load, bool isNew) {
    ParameterDialog panel(tr(simulation::TitleOf(load.kind)), &workspace_);
    PickField* faces = simulation::NeedsFaces(load.kind) ? AddFaces(panel, study, load.faceIds, isNew) : nullptr;
    auto* name = panel.AddText(QStringLiteral("itemName"), tr("Name:"), Text(load.name));
    const auto preset = PresetOf(load.kind);
    const bool hits = load.kind == LoadKind::Speed;
    const auto bodies = simulation::BodiesOf(study);
    QComboBox* target = nullptr;
    QComboBox* mover = nullptr;
    QComboBox* given = nullptr;
    if (hits) {
        target = panel.AddChoice(QStringLiteral("impactTarget"), tr("Hits:"), {tr("A hard floor"), tr("Another part of the study"), tr("Its own supports, which stop it")});
        target->setCurrentIndex(load.hitsFloor || (isNew && bodies.size() < 2 && study.supports.empty()) ? 0 : bodies.size() > 1 ? 1 : 2);
        QStringList names;
        for (const auto& id : bodies) {
            names << workspace_.NameOfPart(id);
        }
        mover = panel.AddChoice(QStringLiteral("impactMover"), tr("Moving part:"), names);
        const auto place = std::ranges::find(bodies, load.bodyId);
        mover->setCurrentIndex(place == bodies.end() ? 0 : static_cast<int>(place - bodies.begin()));
        given = panel.AddChoice(QStringLiteral("impactGiven"), tr("How fast:"), {tr("By the height of the fall"), tr("By the speed")});
        given->setCurrentIndex(isNew ? 0 : 1);
    }
    // Tiny loads would vanish in the rounding of the field.
    auto* magnitude = panel.AddNumber(QStringLiteral("magnitude"), hits ? tr("Speed:") : load.kind == LoadKind::Fan ? tr("Moves:") : tr("Size:"), QStringLiteral(" ") + QString::fromUtf8(simulation::UnitOf(load.kind)),
                                      load.magnitude, -preset.largest, preset.largest, preset.decimals);
    QDoubleSpinBox* height = nullptr;
    QDoubleSpinBox* friction = nullptr;
    if (hits) {
        constexpr double kTwice = 2.0 * constants::kStandardGravity * 1.0e-3; // Speed squared for each mm of the fall
        height = panel.AddLength(QStringLiteral("dropHeight"), tr("Height:"), load.magnitude * load.magnitude / kTwice, 0.0, 1.0e8, 3);
        friction = panel.AddNumber(QStringLiteral("floorFriction"), tr("Friction:"), {}, load.friction, 0.0, 2.0, 3);
        auto* note = panel.AddNote(QStringLiteral("loadNote"));
        const auto show = [&panel, target, mover, given, magnitude, height, friction, note, count = bodies.size()]() {
            const bool falls = given->currentIndex() == 0;
            panel.SetShown(mover, target->currentIndex() == 1 && count > 1);
            panel.SetShown(friction, target->currentIndex() == 0);
            panel.SetShown(height, falls);
            panel.SetShown(magnitude, !falls);
            if (falls) {
                const QSignalBlocker quiet(magnitude);
                magnitude->setValue(std::sqrt(kTwice * height->value()));
            }
            note->setText(falls ? tr("It hits with %1 m/s.").arg(QLocale().toString(magnitude->value(), 'f', 2)) : tr("The parts start where they first touch."));
        };
        connect(&panel, &ParameterDialog::ValueChanged, &panel, show);
        show();
    }
    if (load.kind == LoadKind::Wind) {
        panel.AddNote(QStringLiteral("loadNote"))->setText(tr("The direction is the one that the fluid flows to."));
    } else if (load.kind == LoadKind::FlowSpeed || load.kind == LoadKind::FlowVolume) {
        panel.AddNote(QStringLiteral("loadNote"))->setText(tr("Pick the flat face around the hole. A negative size lets the fluid out."));
    } else if (load.kind == LoadKind::FlowPressure) {
        panel.AddNote(QStringLiteral("loadNote"))->setText(tr("Pick the flat face around the hole. 0 is an open end."));
    } else if (load.kind == LoadKind::Preload) {
        panel.AddNote(QStringLiteral("loadNote"))->setText(tr("Pick the round shank of the bolt. It is tightened with this force first, then the other loads come."));
    }
    QComboBox* source = nullptr;
    if (load.kind == LoadKind::HeatSource && bodies.size() > 1) {
        QStringList names{tr("All parts")};
        for (const auto& id : bodies) {
            names << workspace_.NameOfPart(id);
        }
        source = panel.AddChoice(QStringLiteral("heatPart"), tr("Heat from:"), names);
        source->setCurrentIndex(static_cast<int>(load.bodyId.empty() ? 0 : std::ranges::find(bodies, load.bodyId) - bodies.begin() + 1));
    }
    QDoubleSpinBox* ambient = nullptr;
    if (load.kind == LoadKind::Convection) {
        ambient = panel.AddNumber(QStringLiteral("ambient"), tr("Air or liquid at:"), tr(" °C"), load.ambient, -constants::kZeroCelsius, 5000.0, 2);
    }
    QDoubleSpinBox* diameter = nullptr;
    std::array<QDoubleSpinBox*, 3> at{};
    PickField* opening = nullptr; // Of a fan. A click on a hole or a wall puts it there
    std::vector<std::string> facesBefore = load.faceIds;
    if (load.kind == LoadKind::HeatSpot) {
        diameter = panel.AddLength(QStringLiteral("spotDiameter"), tr("Diameter:"), load.diameter, 0.01, 1.0e5);
        const std::array values{load.at.x, load.at.y, load.at.z};
        for (std::size_t i = 0; i < 3; ++i) {
            const QString axis = QStringLiteral("XYZ").mid(static_cast<qsizetype>(i), 1);
            at[i] = panel.AddLength(QStringLiteral("spot%1").arg(axis), tr("Middle %1:").arg(axis), values[i], -1.0e6, 1.0e6, 4);
        }
        // A new face takes the spot to its middle.
        const auto follow = [this, &study, &facesBefore, faces, at]() {
            const auto now = FaceKeys(study, *faces);
            if (now == facesBefore) {
                return;
            }
            facesBefore = now;
            const auto index = now.empty() ? std::nullopt : FaceIndex(study, now.back());
            const auto shape = workspace_.session_.GetBodyShape(faces->BodyId());
            if (!index || !shape) {
                return;
            }
            const auto places = kernel::KernelAdapter::SampleFace(shape.value, *index, 9);
            if (places.empty()) {
                return;
            }
            kernel::Vec3 middle;
            for (const auto& p : places) {
                middle.x += p.at.x / static_cast<double>(places.size());
                middle.y += p.at.y / static_cast<double>(places.size());
                middle.z += p.at.z / static_cast<double>(places.size());
            }
            // The average is beside a round face and in the hole of a ring.
            const auto nearest = std::ranges::min_element(places, {}, [&middle](const auto& p) {
                return std::hypot(p.at.x - middle.x, p.at.y - middle.y, p.at.z - middle.z);
            });
            at[0]->setValue(nearest->at.x);
            at[1]->setValue(nearest->at.y);
            at[2]->setValue(nearest->at.z);
        };
        connect(&panel, &ParameterDialog::ValueChanged, &panel, follow);
        follow();
    }

    if (load.kind == LoadKind::Fan) {
        PickField field;
        field.optional = true;
        field.manyBodies = true;
        field.request = tr("Click a round hole or a wall");
        field.kinds = {SelectionKind::Edge, SelectionKind::Face};
        const auto& selected = workspace_.selectedItems_;
        if (isNew && selected.size() == 1 && (selected[0].kind == SelectionKind::Edge || selected[0].kind == SelectionKind::Face)) {
            field.items = selected; // From before the command
        }
        opening = panel.AddPickField(QStringLiteral("fanPlace"), tr("Place:"), std::move(field));
        diameter = panel.AddLength(QStringLiteral("fanDiameter"), tr("Diameter:"), load.diameter, 0.01, 1.0e5);
        const std::array values{load.at.x, load.at.y, load.at.z};
        for (std::size_t i = 0; i < 3; ++i) {
            const QString axis = QStringLiteral("XYZ").mid(static_cast<qsizetype>(i), 1);
            at[i] = panel.AddLength(QStringLiteral("fan%1").arg(axis), tr("Middle %1:").arg(axis), values[i], -1.0e6, 1.0e6, 4);
        }
        panel.AddNote(QStringLiteral("loadNote"))->setText(tr("Click the edge or the inside of a round hole, or a flat wall, to put the fan there, or type its place. The direction is the one that it blows to."));
    }

    const bool turning = load.kind == LoadKind::Moment || load.kind == LoadKind::Spin;
    const bool needsDirection = turning || load.kind == LoadKind::Force || load.kind == LoadKind::Bearing || load.kind == LoadKind::Gravity ||
                                load.kind == LoadKind::Wind || load.kind == LoadKind::Fan || hits;
    const bool canFollowFace = turning || load.kind == LoadKind::Force;
    QComboBox* direction = nullptr;
    std::array<QDoubleSpinBox*, 3> parts{};
    if (needsDirection) {
        QStringList items;
        if (canFollowFace) {
            items << (turning ? tr("Axis of the face") : tr("Against the face"));
        }
        items << tr("X") << tr("-X") << tr("Y") << tr("-Y") << tr("Z") << tr("-Z") << tr("Other direction");
        direction = panel.AddChoice(QStringLiteral("direction"), turning ? tr("Around:") : tr("Direction:"), items);
        const int first = canFollowFace ? 1 : 0;
        const int other = static_cast<int>(items.size()) - 1;
        const std::array values{load.direction.x, load.direction.y, load.direction.z};
        for (std::size_t i = 0; i < 3; ++i) {
            const QString axis = QStringLiteral("XYZ").mid(static_cast<qsizetype>(i), 1);
            parts[i] = panel.AddNumber(QStringLiteral("direction%1").arg(axis), tr("%1 part:").arg(axis), {}, values[i], -1.0e6, 1.0e6, 4);
        }
        int current = other;
        if (load.along == LoadDirection::Face && canFollowFace) {
            current = 0;
        } else {
            for (std::size_t i = 0; i < kAxes.size(); ++i) {
                const auto& axis = kAxes.at(i);
                if (axis.x == load.direction.x && axis.y == load.direction.y && axis.z == load.direction.z) {
                    current = first + static_cast<int>(i);
                }
            }
        }
        direction->setCurrentIndex(current);
        const auto show = [&panel, parts, direction, other]() {
            for (auto* part : parts) {
                panel.SetShown(part, direction->currentIndex() == other);
            }
        };
        connect(direction, &QComboBox::currentIndexChanged, &panel, show);
        show();
    }
    if (opening) {
        auto place = [this, opening, diameter, at, direction, before = std::string()]() mutable {
            const std::string now = opening->items.empty() ? std::string() : opening->items.back().subId;
            if (now == before) {
                return;
            }
            before = now;
            if (!now.empty()) {
                PlaceFan(opening->items.back(), *diameter, at, *direction);
            }
        };
        place(); // On what was selected before
        connect(&panel, &ParameterDialog::ValueChanged, &panel, std::move(place));
    }
    const auto read = [&]() {
        simulation::Load now = load;
        if (faces) {
            now.faceIds = FaceKeys(study, *faces);
        }
        if (const auto text = name->text().trimmed(); !text.isEmpty()) {
            now.name = text.toStdString();
        }
        now.magnitude = magnitude->value();
        if (hits) {
            now.hitsFloor = target->currentIndex() == 0;
            now.friction = friction->value();
            now.bodyId = target->currentIndex() == 1 ? bodies.at(static_cast<std::size_t>(std::max(0, mover->currentIndex()))) : std::string();
        }
        if (source) {
            now.bodyId = source->currentIndex() <= 0 ? std::string() : bodies.at(static_cast<std::size_t>(source->currentIndex() - 1));
        }
        if (ambient) {
            now.ambient = ambient->value();
        }
        if (diameter) {
            now.diameter = diameter->value();
            now.at = {at[0]->value(), at[1]->value(), at[2]->value()};
        }
        if (direction) {
            const int axis = direction->currentIndex() - (canFollowFace ? 1 : 0);
            now.along = axis < 0 ? LoadDirection::Face : LoadDirection::Vector;
            if (axis >= 0 && axis < static_cast<int>(kAxes.size())) {
                now.direction = kAxes.at(static_cast<std::size_t>(axis));
            } else if (axis >= 0) {
                now.direction = {parts[0]->value(), parts[1]->value(), parts[2]->value()};
            }
        }
        return now;
    };
    panel.SetCheck([&]() -> QString {
        const auto now = read();
        if (faces) {
            if (const QString problem = FacesProblem(study, *faces); !problem.isEmpty()) {
                return problem;
            }
        }
        // Zero is a real temperature and the pressure of an open end, but no real load.
        if (now.kind != LoadKind::Temperature && now.kind != LoadKind::FlowPressure && now.magnitude == 0.0) {
            return tr("Enter a size other than 0.");
        }
        if (hits && target->currentIndex() == 1 && bodies.size() < 2) {
            return tr("The study has only one part. Add the one that it hits with Edit Study.");
        }
        if ((now.kind == LoadKind::Convection || now.kind == LoadKind::Wind || now.kind == LoadKind::Fan || now.kind == LoadKind::Preload || hits) && now.magnitude < 0.0) {
            return tr("The size must be greater than 0.");
        }
        if (now.kind == LoadKind::Temperature && now.magnitude < -constants::kZeroCelsius) {
            return tr("Nothing can be colder than -273.15 °C.");
        }
        if (now.along == LoadDirection::Vector && needsDirection && now.direction.x == 0.0 && now.direction.y == 0.0 && now.direction.z == 0.0) {
            return tr("Enter a direction.");
        }
        return {};
    });
    Follow(panel, [&]() {
        Study now = study;
        Put(now.loads, read());
        return now;
    });
    const bool accepted = panel.Run();
    if (accepted) {
        load = read();
    }
    EndPanel();
    return accepted;
}

void Simulation::OnLoad(LoadKind kind) {
    auto study = CurrentStudy();
    if (!study) {
        return;
    }
    if (!simulation::Accepts(study->kind, kind)) {
        workspace_.Refuse(tr("A study of the kind %1 has no use for this.").arg(tr(simulation::TitleOf(study->kind))));
        return;
    }
    simulation::Load load;
    load.id = editor_.Get().nextId;
    load.kind = kind;
    load.name = FreshName(study->loads, simulation::TitleOf(kind));
    load.magnitude = PresetOf(kind).value;
    if (kind == LoadKind::Gravity || kind == LoadKind::Bearing || kind == LoadKind::Wind || kind == LoadKind::Fan) {
        load.along = LoadDirection::Vector;
    }
    if (kind == LoadKind::Fan) {
        load.diameter = 40.0;
        load.direction = {1.0, 0.0, 0.0};
        if (const auto box = BoxOf(*study)) { // In front of the parts
            load.at = {box->min.x, 0.5 * (box->min.y + box->max.y), 0.5 * (box->min.z + box->max.z)};
        }
    }
    if (kind == LoadKind::HeatSource) { // From the body that was selected before the command
        const auto bodies = simulation::BodiesOf(*study);
        for (const auto& item : workspace_.selectedItems_) {
            if (bodies.size() > 1 && std::ranges::find(bodies, item.bodyId) != bodies.end()) {
                load.bodyId = item.bodyId;
            }
        }
    }
    if (LoadPanel(*study, load, true)) {
        study->loads.push_back(load);
        Store(std::move(*study), load.id + 1, tr("Added %1.").arg(Text(load.name)));
    }
}

} // namespace spark3d::ui::desktop
