// The panels of the Building tab for reinforcement and for bolted joints
#include "building_forms.hpp"

#include "building_fields.hpp"
#include "spark3d/bim/part_details.hpp"

#include <QCheckBox>
#include <QLabel>
#include <QSpinBox>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace spark3d::ui::desktop {

using bim::IfcDocument;
using bim::IfcElementType;
using bim::JointPlace;
using Made = bim::Result<std::string>;

bool BuildingForms::AskReinforcement(IfcDocument& building, const std::vector<std::string>& ids) {
    ParameterDialog panel(Tr("Reinforcement"), host_.window);
    Prepare(panel);
    const auto first = *building.FindElement(ids.front());
    const bool isMat = first.type == IfcElementType::Slab || first.type == IfcElementType::Footing;
    const bool isColumn = first.type == IfcElementType::Column;
    const auto there = bim::ReinforcementOf(first);
    const auto old = there.value_or(isMat      ? bim::Reinforcement{10.0, 0, 1, 0.0, 150.0, 30.0}
                                    : isColumn ? bim::Reinforcement{16.0, 2, 2, 8.0, 150.0, 30.0}
                                               : bim::Reinforcement{});
    auto* has = panel.AddCheck(QStringLiteral("hasBars"), Tr("With reinforcement"), true);
    auto* bar = panel.AddLength(QStringLiteral("bar"), Tr("Diameter of the bars:"), old.bar, 4.0, 60.0);
    auto* bottom = panel.AddCount(QStringLiteral("bottom"), isColumn ? Tr("Bars on the sides along X:") : Tr("Bars at the bottom:"), old.bottom, 0, 40);
    auto* top = panel.AddCount(QStringLiteral("top"), isColumn ? Tr("Bars on the sides along Y:") : Tr("Bars at the top:"), old.top, 0, 40);
    auto* topMat = panel.AddCheck(QStringLiteral("topMat"), Tr("Also at the top"), old.top > 0);
    auto* stirrup = panel.AddLength(QStringLiteral("stirrup"), Tr("Diameter of the stirrups (0 for none):"), old.stirrup, 0.0, 30.0);
    auto* spacing = panel.AddLength(QStringLiteral("spacing"), isMat ? Tr("Distance of the bars:") : Tr("Distance of the stirrups:"), old.spacing, 30.0, 5000.0);
    auto* cover = panel.AddLength(QStringLiteral("cover"), Tr("Concrete cover:"), old.cover, 5.0, 500.0);
    const auto show = [&]() {
        const bool isOn = has->isChecked();
        for (QWidget* each : std::initializer_list<QWidget*>{bar, spacing, cover}) {
            panel.SetShown(each, isOn);
        }
        for (QWidget* each : std::initializer_list<QWidget*>{bottom, top, stirrup}) {
            panel.SetShown(each, isOn && !isMat);
        }
        panel.SetShown(topMat, isOn && isMat);
    };
    QObject::connect(has, &QCheckBox::toggled, &panel, show);
    show();
    panel.SetHint(Tr("The bars follow the part when it changes. Frame Check says how much steel the bending needs."));
    std::string same;
    return Run(panel, building, same, [&](IfcDocument& made) {
        std::optional<bim::Reinforcement> wanted;
        if (has->isChecked()) {
            wanted = bim::Reinforcement{bar->value(), isMat ? 0 : bottom->value(), isMat ? (topMat->isChecked() ? 1 : 0) : top->value(), isMat ? 0.0 : stirrup->value(), spacing->value(), cover->value()};
        }
        const auto done = bim::Reinforce(made, ids, wanted);
        return done ? Made::Success({}) : Made::Failure(done.error);
    });
}

bool BuildingForms::AskJoint(IfcDocument& building, const std::string& id) {
    ParameterDialog panel(Tr("Steel Joint"), host_.window);
    Prepare(panel);
    const auto part = *building.FindElement(id);
    const bool isFoot = part.type == IfcElementType::Column;
    const std::array places = isFoot ? std::array{JointPlace::Foot, JointPlace::Foot} : std::array{JointPlace::Start, JointPlace::End};
    const std::array there{bim::JointOf(part, places[0]), bim::JointOf(part, places[1])};
    const auto old = there[0] ? *there[0] : there[1].value_or(bim::SteelJoint{isFoot ? 25.0 : 15.0, isFoot ? 20 : 16, 2, 2});
    const bool isNew = !there[0] && !there[1];
    auto* atStart = panel.AddCheck(QStringLiteral("atStart"), isFoot ? Tr("Plate at the foot") : Tr("At the start"), isNew || there[0].has_value());
    auto* atEnd = panel.AddCheck(QStringLiteral("atEnd"), Tr("At the end"), !isFoot && (isNew || there[1].has_value()));
    panel.SetShown(atEnd, !isFoot);
    auto* plate = panel.AddLength(QStringLiteral("plate"), Tr("Thickness of the plate:"), old.plate, 4.0, 200.0);
    QStringList names;
    for (const int size : bim::BoltSizes()) {
        names << QStringLiteral("M%1").arg(size);
    }
    auto* bolt = panel.AddChoice(QStringLiteral("bolt"), Tr("Bolts:"), names);
    const auto& sizes = bim::BoltSizes();
    bolt->setCurrentIndex(static_cast<int>(std::find(sizes.begin(), sizes.end(), old.bolt) - sizes.begin()));
    auto* rows = panel.AddCount(QStringLiteral("rows"), isFoot ? Tr("Bolts along Y:") : Tr("Rows:"), old.rows, isFoot ? 2 : 1, 12);
    auto* columns = panel.AddCount(QStringLiteral("columns"), isFoot ? Tr("Bolts along X:") : Tr("Bolts in each row:"), old.columns, 2, 12);
    auto* strength = panel.AddNote(QStringLiteral("boltStrength"));
    panel.SetShown(strength, !isFoot);
    const auto wanted = [&]() { return bim::SteelJoint{plate->value(), sizes[static_cast<std::size_t>(std::max(0, bolt->currentIndex()))], rows->value(), columns->value()}; };
    const auto tell = [&]() {
        const auto can = bim::StrengthOf(wanted());
        strength->setText(Tr("Together, the bolts of one end carry %1 kN across and %2 kN along them (class 8.8, EN 1993-1-8). The plate and its weld are not checked.")
                              .arg(std::floor(can.shearKn))
                              .arg(std::floor(can.pullKn)));
        panel.FitSoon();
    };
    QObject::connect(&panel, &ParameterDialog::ValueChanged, &panel, tell);
    tell();
    std::string same;
    return Run(panel, building, same, [&](IfcDocument& made) {
        const auto joint = wanted();
        for (std::size_t i = 0; i < (isFoot ? 1U : 2U); ++i) {
            const bool isOn = (i == 0 ? atStart : atEnd)->isChecked();
            if (!isOn && !there[i]) {
                continue;
            }
            if (const auto done = bim::SetJoint(made, id, places[i], isOn ? std::optional(joint) : std::nullopt); !done) {
                return Made::Failure(done.error);
            }
        }
        return Made::Success({});
    });
}

} // namespace spark3d::ui::desktop
