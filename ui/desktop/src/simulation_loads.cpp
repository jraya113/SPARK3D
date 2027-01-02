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

/// The panel of one load of a study
class LoadForm {
public:
    LoadForm(Simulation& simulation, const Simulation::Study& study, simulation::Load& load, bool isNew)
        : simulation_(simulation), study_(study), load_(load), isNew_(isNew) {}

    bool Run();

private:
    void AskBodies();
    void AskSize();
    void AskHeatSpot();
    /// A new face takes the spot to its middle.
    void Follow();
    void AskFan();
    void AskDirection();
    simulation::Load Read();

    Simulation& simulation_;
    const Simulation::Study& study_;
    simulation::Load& load_;
    bool isNew_;
    ParameterDialog panel_{QObject::tr(simulation::TitleOf(load_.kind)), &simulation_.workspace_};
    PickField* faces_ = nullptr;
    QLineEdit* name_ = nullptr;
    Preset preset_;
    bool hits_ = false;
    std::vector<std::string> bodies_;
    QComboBox* target_ = nullptr;
    QComboBox* mover_ = nullptr;
    QComboBox* given_ = nullptr;
    ValueBox* magnitude_ = nullptr;
    QDoubleSpinBox* friction_ = nullptr;
    QComboBox* source_ = nullptr;
    QDoubleSpinBox* ambient_ = nullptr;
    QDoubleSpinBox* diameter_ = nullptr;
    std::array<QDoubleSpinBox*, 3> at_{};
    PickField* opening_ = nullptr; // Of a fan. A click on a hole or a wall puts it there
    std::vector<std::string> facesBefore_;
    bool turning_ = false;
    bool needsDirection_ = false;
    bool canFollowFace_ = false;
    QComboBox* direction_ = nullptr;
    std::array<QDoubleSpinBox*, 3> parts_{};
};

bool LoadForm::Run() {
    faces_ = simulation::NeedsFaces(load_.kind) ? simulation_.AddFaces(panel_, study_, load_.faceIds, isNew_) : nullptr;
    name_ = panel_.AddText(QStringLiteral("itemName"), QObject::tr("Name:"), Text(load_.name));
    preset_ = PresetOf(load_.kind);
    hits_ = load_.kind == LoadKind::Speed;
    bodies_ = simulation::BodiesOf(study_);
    AskBodies();
    // Tiny loads would vanish in the rounding of the field.
    AskSize();
    if (load_.kind == LoadKind::Wind) {
        panel_.AddNote(QStringLiteral("loadNote"))->setText(QObject::tr("The direction is the one that the fluid flows to."));
    } else if (load_.kind == LoadKind::FlowSpeed || load_.kind == LoadKind::FlowVolume) {
        panel_.AddNote(QStringLiteral("loadNote"))->setText(QObject::tr("Pick the flat face around the hole. A negative size lets the fluid out."));
    } else if (load_.kind == LoadKind::FlowPressure) {
        panel_.AddNote(QStringLiteral("loadNote"))->setText(QObject::tr("Pick the flat face around the hole. 0 is an open end."));
    } else if (load_.kind == LoadKind::Preload) {
        panel_.AddNote(QStringLiteral("loadNote"))
            ->setText(QObject::tr(
                "Pick the round shank of the bolt. It is tightened with this force first, then the other loads come."));
    }
    if (load_.kind == LoadKind::HeatSource && bodies_.size() > 1) {
        QStringList names{QObject::tr("All parts")};
        for (const auto& id : bodies_) {
            names << simulation_.workspace_.NameOfPart(id);
        }
        source_ = panel_.AddChoice(QStringLiteral("heatPart"), QObject::tr("Heat from:"), names);
        source_->setCurrentIndex(static_cast<int>(load_.bodyId.empty() ? 0 : std::ranges::find(bodies_, load_.bodyId) - bodies_.begin() + 1));
    }
    if (load_.kind == LoadKind::Convection) {
        ambient_ = panel_.AddNumber(QStringLiteral("ambient"), QObject::tr("Air or liquid at:"), QObject::tr(" °C"),
                                    load_.ambient, -constants::kZeroCelsius, 5000.0, 2);
    }
    facesBefore_ = load_.faceIds;
    AskHeatSpot();

    AskFan();

    turning_ = load_.kind == LoadKind::Moment || load_.kind == LoadKind::Spin;
    needsDirection_ = turning_ || load_.kind == LoadKind::Force || load_.kind == LoadKind::Bearing || load_.kind == LoadKind::Gravity ||
                      load_.kind == LoadKind::Wind || load_.kind == LoadKind::Fan || hits_;
    canFollowFace_ = turning_ || load_.kind == LoadKind::Force;
    AskDirection();
    panel_.SetCheck([&]() -> QString {
        const auto now = Read();
        if (faces_) {
            if (const QString problem = simulation_.FacesProblem(study_, *faces_); !problem.isEmpty()) {
                return problem;
            }
        }
        // Zero is a real temperature and the pressure of an open end, but no real load.
        if (now.kind != LoadKind::Temperature && now.kind != LoadKind::FlowPressure && now.magnitude == 0.0) {
            return QObject::tr("Enter a size other than 0.");
        }
        if (hits_ && target_->currentIndex() == 1 && bodies_.size() < 2) {
            return QObject::tr("The study has only one part. Add the one that it hits with Edit Study.");
        }
        if ((now.kind == LoadKind::Convection || now.kind == LoadKind::Wind || now.kind == LoadKind::Fan ||
             now.kind == LoadKind::Preload || hits_) &&
            now.magnitude < 0.0) {
            return QObject::tr("The size must be greater than 0.");
        }
        if (now.kind == LoadKind::Temperature && now.magnitude < -constants::kZeroCelsius) {
            return QObject::tr("Nothing can be colder than -273.15 °C.");
        }
        if (now.along == LoadDirection::Vector && needsDirection_ && now.direction.x == 0.0 && now.direction.y == 0.0 && now.direction.z == 0.0) {
            return QObject::tr("Enter a direction.");
        }
        return {};
    });
    simulation_.Follow(panel_, [&]() {
        Simulation::Study now = study_;
        Put(now.loads, Read());
        return now;
    });
    const bool accepted = panel_.Run();
    if (accepted) {
        load_ = Read();
    }
    simulation_.EndPanel();
    return accepted;
}

void LoadForm::AskBodies() {
    if (hits_) {
        target_ = panel_.AddChoice(QStringLiteral("impactTarget"), QObject::tr("Hits:"),
                                   {QObject::tr("A hard floor"), QObject::tr("Another part of the study"),
                                    QObject::tr("Its own supports, which stop it")});
        target_->setCurrentIndex(load_.hitsFloor || (isNew_ && bodies_.size() < 2 && study_.supports.empty()) ? 0 : bodies_.size() > 1 ? 1
                                                                                                                                       : 2);
        QStringList names;
        for (const auto& id : bodies_) {
            names << simulation_.workspace_.NameOfPart(id);
        }
        mover_ = panel_.AddChoice(QStringLiteral("impactMover"), QObject::tr("Moving part:"), names);
        const auto place = std::ranges::find(bodies_, load_.bodyId);
        mover_->setCurrentIndex(place == bodies_.end() ? 0 : static_cast<int>(place - bodies_.begin()));
        given_ = panel_.AddChoice(QStringLiteral("impactGiven"), QObject::tr("How fast:"),
                                  {QObject::tr("By the height of the fall"), QObject::tr("By the speed")});
        given_->setCurrentIndex(isNew_ ? 0 : 1);
    }
}

void LoadForm::AskSize() {
    magnitude_ = panel_.AddNumber(QStringLiteral("magnitude"), hits_ ? QObject::tr("Speed:") : load_.kind == LoadKind::Fan ? QObject::tr("Moves:")
                                                                                                                           : QObject::tr("Size:"),
                                  QStringLiteral(" ") + QString::fromUtf8(simulation::UnitOf(load_.kind)),
                                  load_.magnitude, -preset_.largest, preset_.largest, preset_.decimals);
    QDoubleSpinBox* height = nullptr;
    if (hits_) {
        constexpr double kTwice = 2.0 * constants::kStandardGravity * 1.0e-3; // Speed squared for each mm of the fall
        height = panel_.AddLength(QStringLiteral("dropHeight"), QObject::tr("Height:"), load_.magnitude * load_.magnitude / kTwice, 0.0, 1.0e8, 3);
        friction_ = panel_.AddNumber(QStringLiteral("floorFriction"), QObject::tr("Friction:"), {}, load_.friction, 0.0, 2.0, 3);
        auto* note = panel_.AddNote(QStringLiteral("loadNote"));
        const auto show = [this, target = target_, mover = mover_, given = given_, magnitude = magnitude_, height,
                           friction = friction_, note, count = bodies_.size()]() {
            const bool falls = given->currentIndex() == 0;
            panel_.SetShown(mover, target->currentIndex() == 1 && count > 1);
            panel_.SetShown(friction, target->currentIndex() == 0);
            panel_.SetShown(height, falls);
            panel_.SetShown(magnitude, !falls);
            if (falls) {
                const QSignalBlocker quiet(magnitude);
                magnitude->setValue(std::sqrt(kTwice * height->value()));
            }
            note->setText(falls ? QObject::tr("It hits with %1 m/s.").arg(QLocale().toString(magnitude->value(), 'f', 2))
                                : QObject::tr("The parts start where they first touch."));
        };
        QObject::connect(&panel_, &ParameterDialog::ValueChanged, &panel_, show);
        show();
    }
}

void LoadForm::AskHeatSpot() {
    if (load_.kind == LoadKind::HeatSpot) {
        diameter_ = panel_.AddLength(QStringLiteral("spotDiameter"), QObject::tr("Diameter:"), load_.diameter, 0.01, 1.0e5);
        const std::array values{load_.at.x, load_.at.y, load_.at.z};
        for (std::size_t i = 0; i < 3; ++i) {
            const QString axis = QStringLiteral("XYZ").mid(static_cast<qsizetype>(i), 1);
            at_[i] = panel_.AddLength(QStringLiteral("spot%1").arg(axis), QObject::tr("Middle %1:").arg(axis), values[i], -1.0e6, 1.0e6, 4);
        }
        QObject::connect(&panel_, &ParameterDialog::ValueChanged, &panel_, [this]() { Follow(); });
        Follow();
    }
}

void LoadForm::Follow() {
    const auto now = Simulation::FaceKeys(study_, *faces_);
    if (now == facesBefore_) {
        return;
    }
    facesBefore_ = now;
    const auto index = now.empty() ? std::nullopt : simulation_.FaceIndex(study_, now.back());
    const auto shape = simulation_.workspace_.session_.GetBodyShape(faces_->BodyId());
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
    at_[0]->setValue(nearest->at.x);
    at_[1]->setValue(nearest->at.y);
    at_[2]->setValue(nearest->at.z);
}

void LoadForm::AskFan() {
    if (load_.kind == LoadKind::Fan) {
        PickField field;
        field.optional = true;
        field.manyBodies = true;
        field.request = QObject::tr("Click a round hole or a wall");
        field.kinds = {SelectionKind::Edge, SelectionKind::Face};
        const auto& selected = simulation_.workspace_.selectedItems_;
        if (isNew_ && selected.size() == 1 && (selected[0].kind == SelectionKind::Edge || selected[0].kind == SelectionKind::Face)) {
            field.items = selected; // From before the command
        }
        opening_ = panel_.AddPickField(QStringLiteral("fanPlace"), QObject::tr("Place:"), std::move(field));
        diameter_ = panel_.AddLength(QStringLiteral("fanDiameter"), QObject::tr("Diameter:"), load_.diameter, 0.01, 1.0e5);
        const std::array values{load_.at.x, load_.at.y, load_.at.z};
        for (std::size_t i = 0; i < 3; ++i) {
            const QString axis = QStringLiteral("XYZ").mid(static_cast<qsizetype>(i), 1);
            at_[i] = panel_.AddLength(QStringLiteral("fan%1").arg(axis), QObject::tr("Middle %1:").arg(axis), values[i], -1.0e6, 1.0e6, 4);
        }
        panel_.AddNote(QStringLiteral("loadNote"))
            ->setText(QObject::tr(
                "Click the edge or the inside of a round hole, or a flat wall, to put the fan there, or type its place. The direction is the one that it blows to."));
    }
}

void LoadForm::AskDirection() {
    if (needsDirection_) {
        QStringList items;
        if (canFollowFace_) {
            items << (turning_ ? QObject::tr("Axis of the face") : QObject::tr("Against the face"));
        }
        items << QObject::tr("X") << QObject::tr("-X") << QObject::tr("Y") << QObject::tr("-Y") << QObject::tr("Z")
              << QObject::tr("-Z") << QObject::tr("Other direction");
        direction_ = panel_.AddChoice(QStringLiteral("direction"), turning_ ? QObject::tr("Around:") : QObject::tr("Direction:"), items);
        const int first = canFollowFace_ ? 1 : 0;
        const int other = static_cast<int>(items.size()) - 1;
        const std::array values{load_.direction.x, load_.direction.y, load_.direction.z};
        for (std::size_t i = 0; i < 3; ++i) {
            const QString axis = QStringLiteral("XYZ").mid(static_cast<qsizetype>(i), 1);
            parts_[i] = panel_.AddNumber(QStringLiteral("direction%1").arg(axis), QObject::tr("%1 part:").arg(axis), {}, values[i], -1.0e6, 1.0e6, 4);
        }
        int current = other;
        if (load_.along == LoadDirection::Face && canFollowFace_) {
            current = 0;
        } else {
            for (std::size_t i = 0; i < kAxes.size(); ++i) {
                const auto& axis = kAxes.at(i);
                if (axis.x == load_.direction.x && axis.y == load_.direction.y && axis.z == load_.direction.z) {
                    current = first + static_cast<int>(i);
                }
            }
        }
        direction_->setCurrentIndex(current);
        const auto show = [this, parts = parts_, direction = direction_, other]() {
            for (auto* part : parts) {
                panel_.SetShown(part, direction->currentIndex() == other);
            }
        };
        QObject::connect(direction_, &QComboBox::currentIndexChanged, &panel_, show);
        show();
    }
    if (opening_) {
        auto place = [this, opening = opening_, diameter = diameter_, at = at_, direction = direction_, before = std::string()]() mutable {
            const std::string now = opening->items.empty() ? std::string() : opening->items.back().subId;
            if (now == before) {
                return;
            }
            before = now;
            if (!now.empty()) {
                simulation_.PlaceFan(opening->items.back(), *diameter, at, *direction);
            }
        };
        place(); // On what was selected before
        QObject::connect(&panel_, &ParameterDialog::ValueChanged, &panel_, std::move(place));
    }
}

simulation::Load LoadForm::Read() {
    simulation::Load now = load_;
    if (faces_) {
        now.faceIds = Simulation::FaceKeys(study_, *faces_);
    }
    if (const auto text = name_->text().trimmed(); !text.isEmpty()) {
        now.name = text.toStdString();
    }
    now.magnitude = magnitude_->value();
    if (hits_) {
        now.hitsFloor = target_->currentIndex() == 0;
        now.friction = friction_->value();
        now.bodyId = target_->currentIndex() == 1 ? bodies_.at(static_cast<std::size_t>(std::max(0, mover_->currentIndex()))) : std::string();
    }
    if (source_) {
        now.bodyId = source_->currentIndex() <= 0 ? std::string() : bodies_.at(static_cast<std::size_t>(source_->currentIndex() - 1));
    }
    if (ambient_) {
        now.ambient = ambient_->value();
    }
    if (diameter_) {
        now.diameter = diameter_->value();
        now.at = {at_[0]->value(), at_[1]->value(), at_[2]->value()};
    }
    if (direction_) {
        const int axis = direction_->currentIndex() - (canFollowFace_ ? 1 : 0);
        now.along = axis < 0 ? LoadDirection::Face : LoadDirection::Vector;
        if (axis >= 0 && axis < static_cast<int>(kAxes.size())) {
            now.direction = kAxes.at(static_cast<std::size_t>(axis));
        } else if (axis >= 0) {
            now.direction = {parts_[0]->value(), parts_[1]->value(), parts_[2]->value()};
        }
    }
    return now;
}

bool Simulation::LoadPanel(const Study& study, simulation::Load& load, bool isNew) {
    return LoadForm(*this, study, load, isNew).Run();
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
