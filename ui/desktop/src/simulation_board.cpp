// The temperature of a circuit board that is warmed by its components.
#include "simulation.hpp"

#include "parameter_dialog.hpp"

#include "spark3d/constants/physical_constants.hpp"
#include "spark3d/document/document_session.hpp"

#include <QComboBox>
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
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

namespace {

using simulation::LoadKind;

constexpr double kLeastWatts = 1.0e-4; // Less warms a board by less than a tenth of a degree.

constexpr double kThroughBoard = 0.3;  // W/(m K), of the glass fiber between the copper layers
constexpr double kComponent = 10.0;    // The same for a chip with its silicon, metal and plastic together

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

/// The panel that makes a study from the heat of a board
class BoardHeatPanel {
public:
    BoardHeatPanel(Simulation& workspace, const electronics::Device& device, const electronics::DeviceHeat& heat,
                   const std::vector<document::BodySummary>& bodies)
        : workspace_(workspace), device_(device), heat_(heat), bodies_(bodies) {}

    void Run();

private:
    std::vector<document::BodySummary>::const_iterator BodyOf(const std::string& name);
    bool FindAreas();
    void BuildStudy();
    void Ask();
    void AddStudy();

    Simulation& workspace_;
    const electronics::Device& device_;
    const electronics::DeviceHeat& heat_;
    const std::vector<document::BodySummary>& bodies_;
    std::vector<document::BodySummary>::const_iterator board_;
    const kernel::BoundingBox* box_ = nullptr;
    std::string top_;
    std::string bottom_;
    std::vector<std::string> all_;
    std::vector<electronics::ComponentHeat> sources_;
    Simulation::Study study_;
    int id_ = 0;
    double total_ = 0.0;
    std::vector<simulation::Load> parts_; // The same heat for a study with air, from inside the components that have a shape
    std::optional<ParameterDialog> panel_;
    ValueBox* air_ = nullptr;
    QComboBox* how_ = nullptr;
    ValueBox* wind_ = nullptr;
    QComboBox* direction_ = nullptr;
    QComboBox* up_ = nullptr;
    ValueBox* cooling_ = nullptr;
    QSpinBox* layers_ = nullptr;
    ValueBox* coverage_ = nullptr;
    bool accepted_ = false;
};

void BoardHeatPanel::Run() {
    board_ = BodyOf("Board");
    if (board_ == bodies_.end()) {
        workspace_.workspace_.Refuse(QObject::tr("This document has no body with the name Board, which the heat would go into."));
        return;
    }
    box_ = &board_->bounds;
    if (!FindAreas()) {
        return;
    }

    sources_ = heat_.components;
    for (const auto& chip : heat_.unknown) {
        sources_.push_back({chip, heat_.unknownWatts / static_cast<double>(heat_.unknown.size())});
    }
    std::erase_if(sources_, [](const auto& source) { return source.watts < kLeastWatts; });
    if (sources_.empty()) {
        workspace_.workspace_.Refuse(QObject::tr("No component makes enough heat to warm the board."));
        return;
    }

    BuildStudy();

    Ask();
    AddStudy();
    workspace_.EndPanel();
    if (accepted_) {
        workspace_.workspace_.SelectRibbonTabByName(DesktopWorkspace::tr("Simulate"));
        const QString name = Text(study_.name);
        workspace_.Store(std::move(study_), id_, QObject::tr("Added %1. Press Simulate to see how warm the board gets.").arg(name));
    }
}

std::vector<document::BodySummary>::const_iterator BoardHeatPanel::BodyOf(const std::string& name) {
    return std::ranges::find_if(bodies_, [&name](const auto& b) { return b.name == name || b.name.starts_with(name + " ("); });
}

bool BoardHeatPanel::FindAreas() {
    // The largest flat faces at the top and at the bottom
    double topArea = 0.0;
    double bottomArea = 0.0;
    for (const auto& face : workspace_.workspace_.session_.ListFaces(board_->id)) {
        all_.push_back(face.id);
        if (face.info.surfaceType != kernel::FaceSurfaceType::Plane) {
            continue;
        }
        if (face.info.normal.z > 0.99 && face.info.area > topArea) {
            topArea = face.info.area;
            top_ = face.id;
        } else if (face.info.normal.z < -0.99 && face.info.area > bottomArea) {
            bottomArea = face.info.area;
            bottom_ = face.id;
        }
    }
    if (top_.empty() || bottom_.empty()) {
        workspace_.workspace_.Refuse(QObject::tr("The board does not lie flat, so the places of its components are not known."));
        return false;
    }
    return true;
}

void BoardHeatPanel::BuildStudy() {
    study_.kind = simulation::StudyKind::Heat;
    study_.bodyId = board_->id;
    study_.leftOutHoles = 2.0; // Of pins and vias. There are often hundreds, and they hardly change the heat.
    id_ = workspace_.editor_.Get().nextId;
    study_.id = id_++;
    const auto& others = workspace_.editor_.Get().studies;
    for (int number = 1; study_.name.empty() || std::ranges::find(others, study_.name, &Simulation::Study::name) != others.end(); ++number) {
        study_.name = (number == 1 ? QObject::tr("Board Heat") : QObject::tr("Board Heat %1").arg(number)).toStdString();
    }
    for (const auto& source : sources_) {
        const auto component = std::ranges::find(device_.components, source.reference, &electronics::Component::reference);
        if (component == device_.components.end()) {
            continue;
        }
        Footprint place = FromPins(*component);
        const auto body = BodyOf(source.reference);
        if (body != bodies_.end()) {
            const auto& b = body->bounds;
            place = {0.5 * (b.min.x + b.max.x), 0.5 * (b.min.y + b.max.y), b.SizeX() * b.SizeY()};
        }
        simulation::Load load;
        load.id = id_++;
        load.name = source.reference;
        load.kind = LoadKind::HeatSpot;
        load.magnitude = source.watts;
        load.faceIds = {component->onBottom ? bottom_ : top_};
        // A part that hangs over the edge, such as a plug, warms the board there.
        load.at = {std::clamp(place.x, box_->min.x, box_->max.x), std::clamp(place.y, box_->min.y, box_->max.y),
                   component->onBottom ? box_->min.z : box_->max.z};
        load.diameter = std::max(0.5, 2.0 * std::sqrt(place.area / std::numbers::pi));
        parts_.push_back(load);
        if (body != bodies_.end()) {
            auto& inside = parts_.back();
            inside.kind = LoadKind::HeatSource;
            inside.faceIds.clear();
            inside.bodyId = body->id;
        }
        study_.loads.push_back(std::move(load));
        total_ += source.watts;
    }
}

void BoardHeatPanel::Ask() {
    panel_.emplace(QObject::tr("Board Heat"), &workspace_.workspace_);
    air_ = panel_->AddNumber(QStringLiteral("airTemperature"), QObject::tr("Air at:"), QObject::tr(" °C"), 25.0, -constants::kZeroCelsius, 1000.0, 1);
    how_ = panel_->AddChoice(QStringLiteral("cooledBy"), QObject::tr("Cooled by:"),
                             {QObject::tr("Still air"), QObject::tr("Wind"), QObject::tr("A fixed number")});
    wind_ = panel_->AddNumber(QStringLiteral("windSpeed"), QObject::tr("Wind:"), QObject::tr(" m/s"), 2.0, 0.01, 1000.0, 2);
    direction_ = panel_->AddChoice(
        QStringLiteral("windDirection"), QObject::tr("It blows to:"),
        {QObject::tr("X"), QObject::tr("-X"), QObject::tr("Y"), QObject::tr("-Y"), QObject::tr("Z"), QObject::tr("-Z")});
    up_ = panel_->AddChoice(QStringLiteral("airUp"), QObject::tr("Upward is:"), Simulation::UpwardNames());
    cooling_ = panel_->AddNumber(QStringLiteral("cooling"), QObject::tr("Cooling:"), QObject::tr(" W/(m² K)"), 10.0, 0.1, 10000.0, 1);
    layers_ = panel_->AddCount(QStringLiteral("copperLayers"), QObject::tr("Copper layers:"), 2, 1, 32);
    coverage_ = panel_->AddNumber(QStringLiteral("copperCoverage"), QObject::tr("Copper covers:"), QObject::tr(" %"), 50.0, 0.0, 100.0, 0);
    auto* note = panel_->AddNote(QStringLiteral("boardHeatNote"));
    note->setWordWrap(true);
    QStringList lines{QObject::tr("%n component(s) make %1 W of heat.", nullptr, static_cast<int>(study_.loads.size()))
                          .arg(QLocale().toString(total_, 'g', 3))};
    const auto names = [](const std::vector<std::string>& references) {
        QStringList out;
        std::ranges::transform(references, std::back_inserter(out), Text);
        return out.join(QStringLiteral(", "));
    };
    if (!heat_.unknown.empty()) {
        lines << QObject::tr("%1 make %2 W of it together. How much each one makes is not known, so it is shared equally.")
                     .arg(names(heat_.unknown), QLocale().toString(heat_.unknownWatts, 'g', 3));
    }
    if (!heat_.movers.empty()) {
        lines << QObject::tr("The heat of %1 is left out, because most of the power becomes movement.").arg(names(heat_.movers));
    }
    note->setText(lines.join(QStringLiteral("\n\n")));
    const auto show = [this, how = how_, wind = wind_, direction = direction_, up = up_, cooling = cooling_]() {
        panel_->SetShown(wind, how->currentIndex() == 1);
        panel_->SetShown(direction, how->currentIndex() == 1);
        panel_->SetShown(up, how->currentIndex() != 2);
        panel_->SetShown(cooling, how->currentIndex() == 2);
    };
    QObject::connect(how_, &QComboBox::currentIndexChanged, &(*panel_), show);
    show();
    accepted_ = panel_->Run();
}

void BoardHeatPanel::AddStudy() {
    if (accepted_) {
        study_.material = {};
        study_.material.name = QObject::tr("Circuit board (copper layers: %1)").arg(layers_->value()).toStdString();
        study_.material.conductivityWmK = electronics::BoardConductivity(box_->SizeZ(), layers_->value(), 0.01 * coverage_->value());
        if (how_->currentIndex() != 2) {
            study_.kind = simulation::StudyKind::Cooling;
            study_.leftOutHoles = 0.0;
            study_.material.acrossWmK = kThroughBoard;
            study_.loads = std::move(parts_);
            study_.air.celsius = air_->value();
            study_.air.up = Simulation::UpwardAt(up_->currentIndex());
            simulation::Material component;
            component.name = QObject::tr("Electronic component").toStdString();
            component.conductivityWmK = kComponent;
            for (const auto& part : device_.components) { // Also those without heat. They are in the way of the air.
                if (const auto body = BodyOf(part.reference);
                    body != bodies_.end() && body->id != study_.bodyId &&
                    std::ranges::find(study_.others, body->id, &simulation::StudyPart::bodyId) == study_.others.end()) {
                    study_.others.push_back({body->id, component});
                }
            }
            if (how_->currentIndex() == 1) {
                simulation::Load blows;
                blows.id = id_++;
                blows.name = QObject::tr("Wind").toStdString();
                blows.kind = LoadKind::Wind;
                blows.magnitude = wind_->value();
                blows.along = simulation::LoadDirection::Vector;
                const double sign = direction_->currentIndex() % 2 == 0 ? 1.0 : -1.0;
                const int axis = direction_->currentIndex() / 2;
                blows.direction = {axis == 0 ? sign : 0.0, axis == 1 ? sign : 0.0, axis == 2 ? sign : 0.0};
                study_.loads.push_back(std::move(blows));
            }
        }
        simulation::Load convection;
        convection.id = id_++;
        convection.name = QObject::tr("Air").toStdString();
        convection.kind = LoadKind::Convection;
        convection.magnitude = cooling_->value();
        convection.ambient = air_->value();
        convection.faceIds = std::move(all_);
        if (how_->currentIndex() == 2) {
            study_.loads.push_back(std::move(convection));
        }
    }
}

void Simulation::AddBoardHeat(const electronics::Device& device, const electronics::DeviceHeat& heat) {
    const auto bodies = workspace_.session_.ListBodies();
    BoardHeatPanel(*this, device, heat, bodies).Run();
}

} // namespace spark3d::ui::desktop
