// The temperature of a circuit board that is warmed by its components.
#include "simulation.hpp"

#include "parameter_dialog.hpp"

#include "spark3d/document/document_session.hpp"

#include <QDoubleSpinBox>
#include <QLabel>
#include <QLocale>
#include <QSpinBox>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <numbers>
#include <optional>

namespace spark3d::ui::desktop {

namespace {

using simulation::LoadKind;

constexpr double kLeastWatts = 1.0e-4; // Less warms a board by less than a tenth of a degree.

QString Text(const std::string& text) {
    return QString::fromStdString(text);
}

/// The part of the board that a component covers.
struct Footprint {
    double x = 0.0;
    double y = 0.0;
    double area = 9.0; // For a component without a shape and pins
};

Footprint FromPins(const electronics::Component& component) {
    Footprint out{component.position.x, component.position.y};
    if (component.pins.size() < 2) {
        return out;
    }
    kernel::Vec3 low = component.pins.front().position;
    kernel::Vec3 high = low;
    for (const auto& pin : component.pins) {
        low = {std::min(low.x, pin.position.x), std::min(low.y, pin.position.y), 0.0};
        high = {std::max(high.x, pin.position.x), std::max(high.y, pin.position.y), 0.0};
    }
    // The body reaches a little farther than the middles of its pins.
    return {0.5 * (low.x + high.x), 0.5 * (low.y + high.y), (high.x - low.x + 1.0) * (high.y - low.y + 1.0)};
}

} // namespace

void Simulation::AddBoardHeat(const electronics::Device& device, const electronics::DeviceHeat& heat) {
    const auto bodies = workspace_.session_.ListBodies();
    const auto bodyOf = [&bodies](const std::string& name) {
        return std::ranges::find_if(bodies, [&name](const auto& b) { return b.name == name || b.name.starts_with(name + " ("); });
    };
    const auto board = bodyOf("Board");
    if (board == bodies.end()) {
        workspace_.Refuse(tr("This document has no body with the name Board, which the heat would go into."));
        return;
    }
    const auto& box = board->bounds;
    // The largest flat faces at the top and at the bottom
    std::string top;
    std::string bottom;
    double topArea = 0.0;
    double bottomArea = 0.0;
    std::vector<std::string> all;
    for (const auto& face : workspace_.session_.ListFaces(board->id)) {
        all.push_back(face.id);
        if (face.info.surfaceType != kernel::FaceSurfaceType::Plane) {
            continue;
        }
        if (face.info.normal.z > 0.99 && face.info.area > topArea) {
            topArea = face.info.area;
            top = face.id;
        } else if (face.info.normal.z < -0.99 && face.info.area > bottomArea) {
            bottomArea = face.info.area;
            bottom = face.id;
        }
    }
    if (top.empty() || bottom.empty()) {
        workspace_.Refuse(tr("The board does not lie flat, so the places of its components are not known."));
        return;
    }

    auto sources = heat.components;
    for (const auto& chip : heat.unknown) {
        sources.push_back({chip, heat.unknownWatts / static_cast<double>(heat.unknown.size())});
    }
    std::erase_if(sources, [](const auto& source) { return source.watts < kLeastWatts; });
    if (sources.empty()) {
        workspace_.Refuse(tr("No component makes enough heat to warm the board."));
        return;
    }

    Study study;
    study.kind = simulation::StudyKind::Heat;
    study.bodyId = board->id;
    study.leftOutHoles = 2.0; // Of pins and vias. There are often hundreds, and they hardly change the heat.
    int id = editor_.Get().nextId;
    study.id = id++;
    const auto& others = editor_.Get().studies;
    for (int number = 1; study.name.empty() || std::ranges::find(others, study.name, &Study::name) != others.end(); ++number) {
        study.name = (number == 1 ? tr("Board Heat") : tr("Board Heat %1").arg(number)).toStdString();
    }
    double total = 0.0;
    for (const auto& source : sources) {
        const auto component = std::ranges::find(device.components, source.reference, &electronics::Component::reference);
        if (component == device.components.end()) {
            continue;
        }
        Footprint place = FromPins(*component);
        if (const auto body = bodyOf(source.reference); body != bodies.end()) {
            const auto& b = body->bounds;
            place = {0.5 * (b.min.x + b.max.x), 0.5 * (b.min.y + b.max.y), b.SizeX() * b.SizeY()};
        }
        simulation::Load load;
        load.id = id++;
        load.name = source.reference;
        load.kind = LoadKind::HeatSpot;
        load.magnitude = source.watts;
        load.faceIds = {component->onBottom ? bottom : top};
        // A part that hangs over the edge, such as a plug, warms the board there.
        load.at = {std::clamp(place.x, box.min.x, box.max.x), std::clamp(place.y, box.min.y, box.max.y),
                   component->onBottom ? box.min.z : box.max.z};
        load.diameter = std::max(0.5, 2.0 * std::sqrt(place.area / std::numbers::pi));
        study.loads.push_back(std::move(load));
        total += source.watts;
    }

    ParameterDialog panel(tr("Board Heat"), &workspace_);
    auto* air = panel.AddNumber(QStringLiteral("airTemperature"), tr("Air at:"), tr(" °C"), 25.0, -273.15, 1000.0, 1);
    auto* cooling = panel.AddNumber(QStringLiteral("cooling"), tr("Cooling:"), tr(" W/(m² K)"), 10.0, 0.1, 10000.0, 1);
    auto* layers = panel.AddCount(QStringLiteral("copperLayers"), tr("Copper layers:"), 2, 1, 32);
    auto* coverage = panel.AddNumber(QStringLiteral("copperCoverage"), tr("Copper covers:"), tr(" %"), 50.0, 0.0, 100.0, 0);
    auto* note = panel.AddNote(QStringLiteral("boardHeatNote"));
    note->setWordWrap(true);
    QStringList lines{tr("%n component(s) make %1 W of heat.", nullptr, static_cast<int>(study.loads.size())).arg(QLocale().toString(total, 'g', 3))};
    const auto names = [](const std::vector<std::string>& references) {
        QStringList out;
        std::ranges::transform(references, std::back_inserter(out), Text);
        return out.join(QStringLiteral(", "));
    };
    if (!heat.unknown.empty()) {
        lines << tr("%1 make %2 W of it together. How much each one makes is not known, so it is shared equally.")
                     .arg(names(heat.unknown), QLocale().toString(heat.unknownWatts, 'g', 3));
    }
    if (!heat.movers.empty()) {
        lines << tr("The heat of %1 is left out, because most of the power becomes movement.").arg(names(heat.movers));
    }
    note->setText(lines.join(QStringLiteral("\n\n")));
    const bool accepted = panel.Run();
    if (accepted) {
        study.material = {};
        study.material.name = tr("Circuit board (copper layers: %1)").arg(layers->value()).toStdString();
        study.material.conductivityWmK = electronics::BoardConductivity(box.SizeZ(), layers->value(), 0.01 * coverage->value());
        simulation::Load convection;
        convection.id = id++;
        convection.name = tr("Air").toStdString();
        convection.kind = LoadKind::Convection;
        convection.magnitude = cooling->value();
        convection.ambient = air->value();
        convection.faceIds = std::move(all);
        study.loads.push_back(std::move(convection));
    }
    EndPanel();
    if (accepted) {
        workspace_.SelectRibbonTabByName(DesktopWorkspace::tr("Simulate"));
        const QString name = Text(study.name);
        Store(std::move(study), id, tr("Added %1. Press Simulate to see how warm the board gets.").arg(name));
    }
}

} // namespace spark3d::ui::desktop
