#include "building_section_fields.hpp"

#include "building_forms.hpp"
#include "building_type_fields.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/bim/building_types.hpp"
#include "spark3d/bim_engines/profile_catalog.hpp"

#include <QComboBox>
#include <QLineEdit>
#include <QSignalBlocker>

#include <algorithm>
#include <cmath>
#include <utility>

namespace spark3d::ui::desktop {

using Made = bim::Result<std::string>;

SectionFields::SectionFields(ParameterDialog& panel)
    : panel_(panel), family_(panel.AddChoice(QStringLiteral("section"), BuildingForms::Tr("Section:"), {BuildingForms::Tr("Rectangle")})),
      size_(panel.AddChoice(QStringLiteral("sectionSize"), BuildingForms::Tr("Size:"), {})),
      turn_(panel.AddAngle(QStringLiteral("sectionTurn"), BuildingForms::Tr("Turned by:"), 0.0, -360.0, 360.0)) {
    family_->setItemData(0, -1);
    for (const auto& family : bim_engines::ProfileCatalog()) {
        family_->addItem(QString::fromStdString(family.name), family.family);
    }
    QObject::connect(family_, &QComboBox::currentIndexChanged, &panel, [this]() { ListSizes(); });
    ListSizes();
}

void SectionFields::ListSizes() {
    const QSignalBlocker quiet(size_);
    size_->clear();
    for (const auto& family : bim_engines::ProfileCatalog()) {
        if (family.family == family_->currentData().toInt()) {
            for (const auto& size : family.sizes) {
                size_->addItem(QString::fromStdString(size));
            }
            size_->setCurrentIndex(size_->count() / 3);
        }
    }
    panel_.SetShown(size_, isShown_ && size_->count() > 0);
    panel_.SetShown(turn_, isShown_ && IsChosen());
}

bool SectionFields::IsChosen() const {
    return family_->currentIndex() > 0;
}

void SectionFields::Select(const bim::SteelSection& section, double turn) {
    if (section.IsEmpty()) {
        family_->setCurrentIndex(0);
        return;
    }
    turn_->setValue(turn);
    for (const auto& family : bim_engines::ProfileCatalog()) {
        const auto size = std::find(family.sizes.begin(), family.sizes.end(), section.name);
        if (size != family.sizes.end()) {
            family_->setCurrentIndex(family_->findData(family.family));
            size_->setCurrentIndex(static_cast<int>(size - family.sizes.begin()));
            return;
        }
    }
    own_ = section;
    family_->insertItem(1, QString::fromStdString(section.name), -2);
    family_->setCurrentIndex(1);
}

void SectionFields::ShowFor(bool shown, const std::vector<QWidget*>& sizes) {
    isShown_ = shown;
    panel_.SetShown(family_, isShown_);
    panel_.SetShown(size_, isShown_ && size_->count() > 0);
    panel_.SetShown(turn_, isShown_ && IsChosen());
    for (auto* each : sizes) {
        panel_.SetShown(each, shown && !IsChosen());
    }
}

void SectionFields::Show(const TypeFields& type, const std::vector<QWidget*>& sizes, bool shown) {
    ShowFor(shown && !type.IsChosen(), {});
    for (auto* each : sizes) {
        panel_.SetShown(each, !type.IsChosen() && !(shown && IsChosen()));
    }
}

bim::SteelSection SectionFields::Chosen() const {
    const int family = family_->currentData().toInt();
    return family >= 0 ? bim_engines::SectionOf(family, static_cast<std::size_t>(std::max(0, size_->currentIndex()))) : family == -2 ? own_ : bim::SteelSection{};
}

bool SectionFields::IsChanged(const bim::PartForm& old) const {
    return isShown_ && (Chosen().name != old.section.name || (IsChosen() && std::abs(turn_->value() - old.turn) > 1e-6));
}

void SectionFields::Follow(TypeFields& type, std::vector<QWidget*> sizes, QLineEdit* material) {
    const auto show = [this, &type, sizes = std::move(sizes)]() { Show(type, sizes); };
    QObject::connect(type.Box(), &QComboBox::currentIndexChanged, &panel_, show);
    QObject::connect(family_, &QComboBox::currentIndexChanged, &panel_, [this, show, material]() {
        const QString concrete = BuildingForms::Tr("Concrete");
        const QString steel = BuildingForms::Tr("Steel S235");
        if (material && material->text() == (IsChosen() ? concrete : steel)) {
            material->setText(IsChosen() ? steel : concrete);
        }
        show();
    });
    show();
}

Made SectionFields::Apply(bim::IfcDocument& made, const std::vector<std::string>& ids, const Made& last) const {
    if (!last || !isShown_) {
        return last;
    }
    const auto section = Chosen();
    const auto done = bim::GiveSection(made, ids, section, section.IsEmpty() ? 0.0 : turn_->value());
    return done ? last : Made::Failure(done.error);
}

} // namespace spark3d::ui::desktop
