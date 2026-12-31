#include "motion_forms.hpp"

#include "constraint_names.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/assembly/constraint_types.hpp"
#include "spark3d/document/constraint_items.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QLineEdit>
#include <QToolButton>

#include <array>
#include <cmath>

namespace spark3d::ui::desktop {

using motion::Driver;
using Drive = motion::Motor::Drive;

namespace {

constexpr double kLongest = 1.0e5;
constexpr double kStrongest = 1.0e8;
constexpr std::array kDirections{kernel::Vec3{0.0, 0.0, -1.0}, kernel::Vec3{0.0, 0.0, 1.0}, kernel::Vec3{1.0, 0.0, 0.0},
                                 kernel::Vec3{-1.0, 0.0, 0.0}, kernel::Vec3{0.0, 1.0, 0.0}, kernel::Vec3{0.0, -1.0, 0.0}};

QString Tr(const char* text) {
    return QCoreApplication::translate("spark3d::ui::desktop::Motion", text);
}

/// Fills a choice of directions, and keeps one that is not along an axis as an entry of its own.
void FillDirections(QComboBox* choice, const kernel::Vec3& now) {
    const int index = MotionForms::IndexOf(now);
    if (index < 0) {
        choice->addItem(Tr("As it is"));
    }
    choice->setCurrentIndex(index < 0 ? choice->count() - 1 : index);
}

} // namespace

QStringList MotionForms::Directions() {
    return {Tr("Down (-Z)"), Tr("Up (+Z)"), QStringLiteral("+X"), QStringLiteral("-X"), QStringLiteral("+Y"), QStringLiteral("-Y")};
}

kernel::Vec3 MotionForms::DirectionAt(int index) { return kDirections.at(static_cast<std::size_t>(index)); }

int MotionForms::IndexOf(const kernel::Vec3& d) {
    const double length = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
    for (std::size_t i = 0; i < kDirections.size(); ++i) {
        const auto& way = kDirections[i];
        if (length > 0.0 && (way.x * d.x + way.y * d.y + way.z * d.z) / length > 1.0 - 1.0e-9) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

bool MotionForms::Finish(ParameterDialog& panel) {
    const bool accepted = panel.Run();
    host_.endPicks();
    return accepted;
}

bool MotionForms::Ask(motion::MotionStudy& study) {
    ParameterDialog panel(Tr("Motion Study"), &host_.window);
    panel.SetEvaluator(host_.evaluate);
    panel.SetSection(ParameterDialog::Section::Input);
    auto* name = panel.AddText(QStringLiteral("studyName"), Tr("Name:"), QString::fromStdString(study.name));
    auto* seconds = panel.AddNumber(QStringLiteral("seconds"), Tr("Duration:"), QStringLiteral(" s"), study.seconds, 0.05, 120.0, 2);
    panel.SetSection(ParameterDialog::Section::Behavior);
    auto* gravity = panel.AddCheck(QStringLiteral("gravity"), Tr("Gravity"), study.hasGravity);
    auto* down = panel.AddChoice(QStringLiteral("down"), Tr("Things fall:"), Directions());
    FillDirections(down, study.down);
    auto* collides = panel.AddCheck(QStringLiteral("collides"), Tr("Parts stop each other"), study.collides);
    collides->setToolTip(Tr("Parts that a joint connects still pass through each other"));
    auto* floor = panel.AddCheck(QStringLiteral("floor"), Tr("Floor"), study.hasFloor);
    auto* drop = panel.AddLength(QStringLiteral("floorDrop"), Tr("Floor, below the lowest part:"), study.floorDrop, 0.0, kLongest);
    auto* friction = panel.AddNumber(QStringLiteral("friction"), Tr("Friction where parts touch:"), {}, study.friction, 0.0, 2.0, 2);
    auto* bounce = panel.AddNumber(QStringLiteral("bounce"), Tr("Bounce (0 to 1):"), {}, study.bounce, 0.0, 1.0, 2);
    const auto show = [&]() {
        panel.SetShown(down, gravity->isChecked() || floor->isChecked());
        panel.SetShown(drop, floor->isChecked());
    };
    QObject::connect(gravity, &QCheckBox::toggled, &panel, show);
    QObject::connect(floor, &QCheckBox::toggled, &panel, show);
    show();
    panel.FoldRareInputs({QStringLiteral("friction"), QStringLiteral("bounce")});
    if (!Finish(panel)) {
        return false;
    }
    if (const auto text = name->text().trimmed(); !text.isEmpty()) {
        study.name = text.toStdString();
    }
    study.seconds = seconds->value();
    study.hasGravity = gravity->isChecked();
    if (down->currentIndex() < static_cast<int>(kDirections.size())) {
        study.down = DirectionAt(down->currentIndex());
    }
    study.collides = collides->isChecked();
    study.hasFloor = floor->isChecked();
    study.floorDrop = drop->value();
    study.friction = friction->value();
    study.bounce = bounce->value();
    return true;
}

bool MotionForms::Ask(Driver& driver) {
    switch (driver.kind) {
    case Driver::Kind::Motor: return AskMotor(driver);
    case Driver::Kind::Spring: return AskSpring(driver);
    case Driver::Kind::Force: return AskForce(driver);
    }
    return false;
}

std::function<void()> MotionForms::AddTimes(ParameterDialog& panel, Driver& driver) {
    auto* from = panel.AddNumber(QStringLiteral("from"), Tr("Starts after:"), QStringLiteral(" s"), driver.from, 0.0, 120.0, 3);
    auto* until = panel.AddNumber(QStringLiteral("until"), Tr("Ends after (0 for never):"), QStringLiteral(" s"), driver.until, 0.0, 120.0, 3);
    return [from, until, &driver]() {
        driver.from = from->value();
        driver.until = until->value();
    };
}

bool MotionForms::AskMotor(Driver& driver) {
    ParameterDialog panel(Tr("Motor"), &host_.window);
    panel.SetEvaluator(host_.evaluate);
    panel.SetSection(ParameterDialog::Section::Input);
    auto* name = panel.AddText(QStringLiteral("driverName"), Tr("Name:"), QString::fromStdString(driver.name));
    auto* joint = panel.AddChoice(QStringLiteral("joint"), Tr("Joint:"), {});
    const auto& wanted = driver.jointId.empty() ? host_.selectedJoint : driver.jointId;
    for (const auto& f : host_.session.ListFeatures()) {
        const auto kind = KindOf(f);
        if (f.type == document::FeatureType::Constraint && assembly::IsJoint(kind) && (assembly::CanTurn(kind) || assembly::CanSlide(kind)) && !f.suppressed) {
            joint->addItem(QString::fromStdString(f.name), QString::fromStdString(f.id));
            if (f.id == wanted) {
                joint->setCurrentIndex(joint->count() - 1);
            }
        }
    }
    const auto kindNow = [&]() {
        const auto f = host_.session.GetFeature(joint->currentData().toString().toStdString());
        return f ? KindOf(*f) : assembly::ConstraintKind::Rigid;
    };
    auto* motion = panel.AddChoice(QStringLiteral("motion"), Tr("The motor:"), {Tr("Turns it"), Tr("Slides it")});
    motion->setCurrentIndex(driver.slides || !assembly::CanTurn(kindNow()) ? 1 : 0);
    panel.SetSection(ParameterDialog::Section::Behavior);
    auto* drive = panel.AddChoice(QStringLiteral("drive"), Tr("Given:"), {Tr("Speed"), Tr("Torque or force"), Tr("Position")});
    drive->setCurrentIndex(static_cast<int>(driver.drive));
    const auto value = [&](const char* id, const QString& label, const QString& unit, Drive of, bool slides, double usual, double most) {
        const bool isIt = driver.drive == of && driver.slides == slides;
        return panel.AddNumber(QString::fromLatin1(id), label, unit, isIt ? driver.value : usual, -most, most, 3);
    };
    const std::array<std::array<ValueBox*, 2>, 3> boxes{
        std::array{value("rpm", Tr("Speed:"), QStringLiteral(" rpm"), Drive::Speed, false, 60.0, 20000.0),
                   value("slideSpeed", Tr("Speed:"), QStringLiteral(" mm/s"), Drive::Speed, true, 100.0, 1.0e6)},
        std::array{value("torque", Tr("Torque:"), QStringLiteral(" N·m"), Drive::Effort, false, 1.0, kStrongest),
                   value("slideForce", Tr("Force:"), QStringLiteral(" N"), Drive::Effort, true, 10.0, kStrongest)},
        std::array{value("turnTo", Tr("Turn it by:"), QStringLiteral("°"), Drive::Position, false, 90.0, 1.0e6),
                   value("slideTo", Tr("Slide it by:"), QStringLiteral(" mm"), Drive::Position, true, 50.0, kLongest)}};
    auto* most = panel.AddNumber(QStringLiteral("most"), Tr("Strongest (0 for any):"), QStringLiteral(" N·m"), driver.most, 0.0, kStrongest, 3);
    const auto takeTimes = AddTimes(panel, driver);
    const auto show = [&]() {
        const auto kind = kindNow();
        panel.SetShown(motion, assembly::CanTurn(kind) && assembly::CanSlide(kind));
        if (assembly::CanTurn(kind) != assembly::CanSlide(kind)) {
            motion->setCurrentIndex(assembly::CanSlide(kind) ? 1 : 0);
        }
        for (int i = 0; i < 3; ++i) {
            for (int slides = 0; slides < 2; ++slides) {
                panel.SetShown(boxes[static_cast<std::size_t>(i)][static_cast<std::size_t>(slides)], drive->currentIndex() == i && motion->currentIndex() == slides);
            }
        }
        panel.SetShown(most, drive->currentIndex() == static_cast<int>(Drive::Speed));
        most->ShowAsNumber(motion->currentIndex() == 1 ? QStringLiteral(" N") : QStringLiteral(" N·m"));
    };
    for (auto* choice : {joint, motion, drive}) {
        QObject::connect(choice, &QComboBox::currentIndexChanged, &panel, show);
    }
    show();
    const auto take = [&]() {
        driver.name = name->text().trimmed().isEmpty() ? driver.name : name->text().trimmed().toStdString();
        driver.jointId = joint->currentData().toString().toStdString();
        driver.slides = motion->currentIndex() == 1;
        driver.drive = static_cast<Drive>(drive->currentIndex());
        driver.value = boxes[static_cast<std::size_t>(drive->currentIndex())][driver.slides ? 1 : 0]->value();
        driver.most = driver.drive == Drive::Speed ? most->value() : 0.0;
        takeTimes();
    };
    const auto before = driver;
    panel.SetCheck([&]() {
        take();
        return QString::fromStdString(motion::ProblemOf(driver));
    });
    panel.FoldRareInputs({QStringLiteral("most"), QStringLiteral("from")});
    if (!Finish(panel)) {
        driver = before;
        return false;
    }
    take();
    return true;
}

PickField* MotionForms::AddPlace(ParameterDialog& panel, const char* name, const QString& label, const std::string& bodyId, const std::string& itemId,
                                 bool isOptional) const {
    PickField wanted;
    wanted.request = isOptional ? Tr("Select a face or an edge, or leave it out") : Tr("Select a face or an edge");
    wanted.kinds = {viewport::SelectionKind::Face, viewport::SelectionKind::Edge};
    wanted.optional = isOptional;
    auto* field = panel.AddPickField(QString::fromLatin1(name), label, std::move(wanted));
    if (!itemId.empty()) {
        const bool isEdge = itemId.find("/edge/") != std::string::npos;
        panel.SetItems(field, {{isEdge ? viewport::SelectionKind::Edge : viewport::SelectionKind::Face, bodyId, itemId, -1, itemId}});
    } else if (!isOptional) {
        for (const auto& item : host_.selected) {
            if (field->Takes(item.kind)) {
                panel.SetItems(field, {item});
                break;
            }
        }
    }
    return field;
}

bool MotionForms::AskSpring(Driver& driver) {
    ParameterDialog panel(Tr("Spring"), &host_.window);
    panel.SetEvaluator(host_.evaluate);
    host_.connectPicks(panel);
    panel.SetSection(ParameterDialog::Section::Input);
    auto* name = panel.AddText(QStringLiteral("driverName"), Tr("Name:"), QString::fromStdString(driver.name));
    auto* first = AddPlace(panel, "firstEnd", Tr("From:"), driver.bodyId, driver.itemId, false);
    auto* to = panel.AddChoice(QStringLiteral("to"), Tr("To:"), {Tr("Another part"), Tr("A fixed point")});
    to->setCurrentIndex(driver.itemId.empty() || !driver.otherItemId.empty() ? 0 : 1);
    auto* second = AddPlace(panel, "secondEnd", Tr("On:"), driver.otherBodyId, driver.otherItemId, true);
    const std::array at{panel.AddLength(QStringLiteral("placeX"), QStringLiteral("X:"), driver.place.x, -kLongest, kLongest),
                        panel.AddLength(QStringLiteral("placeY"), QStringLiteral("Y:"), driver.place.y, -kLongest, kLongest),
                        panel.AddLength(QStringLiteral("placeZ"), QStringLiteral("Z:"), driver.place.z, -kLongest, kLongest)};
    panel.SetSection(ParameterDialog::Section::Behavior);
    auto* stiffness = panel.AddNumber(QStringLiteral("stiffness"), Tr("Stiffness:"), QStringLiteral(" N/mm"), driver.newtonPerMm, 0.0, kStrongest, 4);
    auto* damping = panel.AddNumber(QStringLiteral("damping"), Tr("Damping:"), QStringLiteral(" N·s/mm"), driver.damping, 0.0, kStrongest, 5);
    auto* rest = panel.AddLength(QStringLiteral("restLength"), Tr("Length without load (0 for the length now):"), driver.restLength, 0.0, kLongest);
    const auto show = [&]() {
        const bool isPoint = to->currentIndex() == 1;
        panel.SetShown(second->button, !isPoint);
        for (auto* box : at) {
            panel.SetShown(box, isPoint);
        }
    };
    QObject::connect(to, &QComboBox::currentIndexChanged, &panel, show);
    show();
    const auto before = driver;
    panel.SetCheck([&]() {
        driver.name = name->text().trimmed().isEmpty() ? driver.name : name->text().trimmed().toStdString();
        driver.bodyId = first->BodyId();
        driver.itemId = first->FirstId();
        const bool isPoint = to->currentIndex() == 1;
        driver.otherBodyId = isPoint ? std::string() : second->BodyId();
        driver.otherItemId = isPoint ? std::string() : second->FirstId();
        driver.place = {at[0]->value(), at[1]->value(), at[2]->value()};
        driver.newtonPerMm = stiffness->value();
        driver.damping = damping->value();
        driver.restLength = rest->value();
        if (!isPoint && driver.otherItemId.empty()) {
            return Tr("Select the other end too, or choose A fixed point.");
        }
        if (!isPoint && driver.otherBodyId == driver.bodyId) {
            return Tr("The ends of a spring lie on two different parts.");
        }
        return QString::fromStdString(motion::ProblemOf(driver));
    });
    panel.FoldRareInputs({QStringLiteral("restLength")});
    if (!Finish(panel)) {
        driver = before;
        return false;
    }
    return true;
}

bool MotionForms::AskForce(Driver& driver) {
    ParameterDialog panel(Tr("Force"), &host_.window);
    panel.SetEvaluator(host_.evaluate);
    host_.connectPicks(panel);
    panel.SetSection(ParameterDialog::Section::Input);
    auto* name = panel.AddText(QStringLiteral("driverName"), Tr("Name:"), QString::fromStdString(driver.name));
    auto* place = AddPlace(panel, "place", Tr("Acts on:"), driver.bodyId, driver.itemId, false);
    panel.SetSection(ParameterDialog::Section::Behavior);
    auto* newton = panel.AddNumber(QStringLiteral("newton"), Tr("Force:"), QStringLiteral(" N"), driver.value, -kStrongest, kStrongest, 3);
    auto* direction = panel.AddChoice(QStringLiteral("direction"), Tr("Direction:"), QStringList{Tr("Into the face, or along the edge")} + Directions());
    if (driver.alongFace) {
        direction->setCurrentIndex(0);
    } else if (const int index = IndexOf(driver.direction); index >= 0) {
        direction->setCurrentIndex(index + 1);
    } else {
        direction->addItem(Tr("As it is"));
        direction->setCurrentIndex(direction->count() - 1);
    }
    auto* flip = panel.AddCheck(QStringLiteral("flip"), Tr("The other way round"), driver.flipped);
    auto* turns = panel.AddCheck(QStringLiteral("turns"), Tr("Turns with the part"), driver.turnsWithPart);
    const auto takeTimes = AddTimes(panel, driver);
    const auto before = driver;
    panel.SetCheck([&]() {
        driver.name = name->text().trimmed().isEmpty() ? driver.name : name->text().trimmed().toStdString();
        driver.bodyId = place->BodyId();
        driver.itemId = place->FirstId();
        driver.value = newton->value();
        driver.alongFace = direction->currentIndex() == 0;
        if (const int index = direction->currentIndex() - 1; index >= 0 && index < static_cast<int>(kDirections.size())) {
            driver.direction = DirectionAt(index);
        }
        driver.flipped = flip->isChecked();
        driver.turnsWithPart = turns->isChecked();
        takeTimes();
        return QString::fromStdString(motion::ProblemOf(driver));
    });
    panel.FoldRareInputs({QStringLiteral("from")});
    if (!Finish(panel)) {
        driver = before;
        return false;
    }
    return true;
}

} // namespace spark3d::ui::desktop
