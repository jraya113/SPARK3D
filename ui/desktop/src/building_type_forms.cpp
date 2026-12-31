// The types of walls, floors, doors and other parts of a building: how a panel offers them, and the panel that changes them.
#include "building_forms.hpp"

#include "building_fields.hpp"
#include "building_type_fields.hpp"
#include "choice_search.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/building_types.hpp"
#include "spark3d/bim/plain_text.hpp"
#include "spark3d/bim/room_envelope.hpp"
#include "spark3d/materials/material_library.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QToolButton>

#include <algorithm>
#include <array>
#include <memory>
#include <utility>

namespace spark3d::ui::desktop {

using bim::IfcDocument;
using bim::IfcElementType;
using bim::IfcFamilyType;
using bim::TypeLayer;
using Made = bim::Result<std::string>;

// --- Fields for other panels ---

QLineEdit* AddMaterial(ParameterDialog& panel, const QString& name, const QString& label, const QString& value) {
    auto* box = panel.AddText(name, label, value);
    static const QStringList kNames = []() {
        QStringList names;
        for (const auto& each : materials::Library()) {
            names << QString::fromStdString(each.name);
        }
        names.sort(Qt::CaseInsensitive);
        return names;
    }();
    SearchWhileTyping(*box, kNames);
    return box;
}

QString NameOf(const IfcFamilyType& type) {
    const QString name = QString::fromStdString(type.typeName.empty() ? type.typeId : type.typeName);
    const bool isPlain = type.familyName.empty() || type.familyName == bim::KindName(type.category);
    return isPlain ? name : QStringLiteral("%1: %2").arg(QString::fromStdString(type.familyName), name);
}

TypeFields::TypeFields(ParameterDialog& panel, const IfcDocument& building, const QString& none)
    : panel_(panel), all_(building.FamilyTypes()), none_(none), box_(panel.AddChoice(QStringLiteral("type"), BuildingForms::Tr("Type:"), {none})) {
    panel_.SetShown(box_, false);
}

void TypeFields::SetKind(IfcElementType kind) {
    {
        const QSignalBlocker quiet(box_);
        box_->clear();
        box_->addItem(none_, QString());
        for (const auto& type : all_) {
            if (type.category == kind) {
                box_->addItem(NameOf(type), QString::fromStdString(type.typeId));
            }
        }
        box_->setCurrentIndex(0);
    }
    panel_.SetShown(box_, box_->count() > 1);
    emit box_->currentIndexChanged(0);
}

void TypeFields::Select(const std::string& typeId) {
    box_->setCurrentIndex(std::max(0, box_->findData(QString::fromStdString(typeId))));
}

std::string TypeFields::Id() const {
    return box_->currentData().toString().toStdString();
}

const IfcFamilyType* TypeFields::Type() const {
    const auto found = std::find_if(all_.begin(), all_.end(), [id = Id()](const auto& each) { return each.typeId == id; });
    return found == all_.end() ? nullptr : &*found;
}

double TypeFields::Width(double typed) const {
    const auto* type = Type();
    return type ? type->defaultWidthOrThicknessM : typed;
}

double TypeFields::Height(double typed) const {
    const auto* type = Type();
    return type ? type->defaultHeightOrDepthM : typed;
}

std::string TypeFields::Material(const std::string& typed) const {
    const auto* type = Type();
    return type ? type->materialName : typed;
}

Made TypeFields::Apply(IfcDocument& made, const std::vector<std::string>& ids, const Made& last) const {
    if (!last || !IsChosen()) {
        return last;
    }
    if (const auto done = bim::ApplyType(made, ids, Id()); !done) {
        return Made::Failure(done.error);
    }
    const auto types = made.FamilyTypes();
    for (const auto& type : types) {
        const bool isOld = std::any_of(all_.begin(), all_.end(), [&](const auto& each) { return each.typeId == type.typeId; });
        if (!isOld && bim::PartsOfType(made, type.typeId) == 0) {
            made.RemoveFamilyType(type.typeId);
        }
    }
    return last;
}

// --- The panel for types ---

namespace {

constexpr std::array kKinds{IfcElementType::Wall,   IfcElementType::Slab, IfcElementType::Roof,    IfcElementType::Door, IfcElementType::Window,
                            IfcElementType::Column, IfcElementType::Beam, IfcElementType::Footing, IfcElementType::Duct, IfcElementType::Pipe};

/// The layers of a wall, a floor or a roof as a table, with the selected one in two fields below it
class LayerFields {
public:
    LayerFields(ParameterDialog& panel, QObject& context) : panel_(panel) {
        table_ = new QTableWidget(0, 2, &panel);
        table_->setObjectName(QStringLiteral("layers"));
        table_->setHorizontalHeaderLabels({BuildingForms::Tr("Layer"), BuildingForms::Tr("Thickness")});
        table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table_->setSelectionBehavior(QAbstractItemView::SelectRows);
        table_->setSelectionMode(QAbstractItemView::SingleSelection);
        table_->setMinimumHeight(150);
        table_->setWordWrap(false);
        table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
        table_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        panel.AddWidget(table_);
        bar_ = new QWidget(&panel);
        auto* line = new QHBoxLayout(bar_);
        line->setContentsMargins(0, 0, 0, 0);
        line->setSpacing(3);
        const auto tool = [&](const char* name, const QString& text, std::function<void()> action) {
            auto* button = new QToolButton(bar_);
            button->setObjectName(QString::fromLatin1(name));
            button->setText(text);
            line->addWidget(button);
            QObject::connect(button, &QToolButton::clicked, &context, std::move(action));
            return button;
        };
        tool("addLayer", BuildingForms::Tr("Add"), [this]() {
            layers_.insert(layers_.begin() + static_cast<std::ptrdiff_t>(At()) + 1, layers_[At()]);
            Changed(At() + 1);
        });
        remove_ = tool("removeLayer", BuildingForms::Tr("Remove"), [this]() {
            layers_.erase(layers_.begin() + static_cast<std::ptrdiff_t>(At()));
            Changed(At());
        });
        up_ = tool("layerUp", BuildingForms::Tr("Up"), [this]() { Swap(At() - 1); });
        down_ = tool("layerDown", BuildingForms::Tr("Down"), [this]() { Swap(At() + 1); });
        line->addStretch(1);
        panel.AddWidget(bar_);
        material_ = AddMaterial(panel, QStringLiteral("layerMaterial"), BuildingForms::Tr("Material:"), {});
        thickness_ = panel.AddLength(QStringLiteral("layerThickness"), BuildingForms::Tr("Thickness:"), 0.0, 0.0, 10000.0);
        QObject::connect(table_, &QTableWidget::currentCellChanged, &context, [this](int row) {
            if (row >= 0) {
                ShowOne();
            }
        });
        QObject::connect(material_, &QLineEdit::textChanged, &context, [this]() {
            layers_[At()].material = TextOf(material_);
            ShowAll(At());
            emit panel_.ValueChanged(); // The one from the field came before the layer had the new value.
        });
        QObject::connect(thickness_, &ValueBox::valueChanged, &context, [this]() {
            layers_[At()].thickness = Meters(thickness_);
            ShowAll(At());
            emit panel_.ValueChanged();
        });
    }

    void Set(std::vector<TypeLayer> layers) {
        layers_ = std::move(layers);
        ShowAll(0);
        ShowOne();
    }
    [[nodiscard]] const std::vector<TypeLayer>& Layers() const { return layers_; }

    void SetShown(bool shown) const {
        table_->setVisible(shown);
        bar_->setVisible(shown);
        panel_.SetShown(material_, shown);
        panel_.SetShown(thickness_, shown);
    }

private:
    [[nodiscard]] std::size_t At() const { return std::min(static_cast<std::size_t>(std::max(0, table_->currentRow())), layers_.size() - 1); }

    void Swap(std::size_t with) {
        if (with < layers_.size()) {
            std::swap(layers_[At()], layers_[with]);
            Changed(with);
        }
    }

    void Changed(std::size_t selected) {
        ShowAll(std::min(selected, layers_.size() - 1));
        ShowOne();
        emit panel_.ValueChanged();
    }

    void ShowAll(std::size_t selected) {
        const QSignalBlocker quiet(table_);
        table_->setRowCount(static_cast<int>(layers_.size()));
        for (int i = 0; i < table_->rowCount(); ++i) {
            const auto& layer = layers_[static_cast<std::size_t>(i)];
            table_->setItem(i, 0, new QTableWidgetItem(QString::fromStdString(layer.material)));
            table_->setItem(i, 1, new QTableWidgetItem(viewport::LengthText(layer.thickness * kMm, panel_.Unit())));
            table_->item(i, 1)->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        }
        table_->setCurrentCell(static_cast<int>(selected), 0);
    }

    void ShowOne() {
        const QSignalBlocker one(material_);
        const QSignalBlocker two(thickness_);
        const auto& layer = layers_[At()];
        material_->setText(QString::fromStdString(layer.material));
        thickness_->setValue(layer.thickness * kMm);
        remove_->setEnabled(layers_.size() > 1);
        up_->setEnabled(At() > 0);
        down_->setEnabled(At() + 1 < layers_.size());
    }

    ParameterDialog& panel_;
    std::vector<TypeLayer> layers_{{"Concrete", 0.2}}; // Never empty
    QTableWidget* table_ = nullptr;
    QWidget* bar_ = nullptr;
    QToolButton* remove_ = nullptr;
    QToolButton* up_ = nullptr;
    QToolButton* down_ = nullptr;
    QLineEdit* material_ = nullptr;
    ValueBox* thickness_ = nullptr;
};

IfcFamilyType Starter(IfcElementType kind) {
    IfcFamilyType type;
    type.familyName = bim::KindName(kind);
    type.category = kind;
    using enum IfcElementType;
    switch (kind) {
    case Wall:
        bim::SetLayers(type, {{"Brick, Fired Clay", 0.115}, {"Mineral Wool", 0.14}, {"Brick, Fired Clay", 0.175}, {"Gypsum Plaster", 0.015}});
        break;
    case Slab: bim::SetLayers(type, {{"Oak, White", 0.015}, {"Polystyrene Foam (EPS)", 0.04}, {"Concrete C25/30", 0.2}}); break;
    case Roof: bim::SetLayers(type, {{"Bitumen", 0.005}, {"Mineral Wool", 0.2}, {"Concrete C25/30", 0.2}}); break;
    case Door: type.materialName = "Wood"; break;
    case Window: type.materialName = "Aluminum / Glass"; break;
    case Duct: type.materialName = "Galvanized steel"; break;
    case Pipe: type.materialName = "Copper"; break;
    default: type.materialName = "Concrete C30/37"; break;
    }
    const auto sizes = kind == Door     ? std::pair{0.9, 2.1}
                       : kind == Window ? std::pair{1.2, 1.2}
                       : kind == Beam   ? std::pair{0.25, 0.4}
                       : kind == Duct   ? std::pair{0.4, 0.25}
                       : kind == Pipe   ? std::pair{0.06, 0.06}
                       : kind == Footing ? std::pair{1.3, 1.3}
                                        : std::pair{0.3, 0.3};
    if (type.layers.empty()) {
        type.defaultWidthOrThicknessM = sizes.first;
        type.defaultHeightOrDepthM = sizes.second;
    }
    return type;
}

} // namespace

bool BuildingForms::AskTypes(IfcDocument& building, const std::string& typeId) {
    ParameterDialog panel(Tr("Types"), host_.window);
    Prepare(panel);
    panel.FitWidth();
    QStringList kindNames;
    for (const auto kind : kKinds) {
        kindNames << Tr(bim::KindName(kind));
    }
    auto* kinds = panel.AddChoice(QStringLiteral("typeKind"), Tr("Kind:"), kindNames);
    TypeFields types(panel, building, Tr("A new type"));
    auto* name = panel.AddText(QStringLiteral("typeName"), Tr("Name:"), {});
    LayerFields layers(panel, panel);
    auto* material = AddMaterial(panel, QStringLiteral("material"), Tr("Material:"), {});
    auto* width = panel.AddLength(QStringLiteral("width"), Tr("Width:"), 0.0, 0.0, kFar);
    auto* height = panel.AddLength(QStringLiteral("height"), Tr("Height:"), 0.0, 0.0, kFar);
    auto* fire = panel.AddText(QStringLiteral("fireRating"), Tr("Fire rating:"), {});
    auto* cost = panel.AddNumber(QStringLiteral("cost"), Tr("Cost per m³:"), {}, 0.0, 0.0, 1.0e9, 2);
    auto* loss = panel.AddNumber(QStringLiteral("heatLoss"), Tr("Heat loss (U-value):"), QStringLiteral(" W/(m² K)"), 0.0, 0.0, 10.0, 2);
    auto* sun = panel.AddNumber(QStringLiteral("solarGain"), Tr("Heat of the sun (g-value):"), {}, 0.0, 0.0, 1.0, 2);
    auto* light = panel.AddNumber(QStringLiteral("glassLight"), Tr("Light through it:"), {}, 0.0, 0.0, 1.0, 2);
    const std::array<std::pair<const char*, QDoubleSpinBox*>, 3> glass{{{bim::kTransmittance, loss}, {bim::kSolarGain, sun}, {bim::kLightTransmission, light}}};
    for (const auto& [key, box] : glass) {
        box->setSpecialValueText(Tr("Usual"));
    }
    auto* removes = panel.AddCheck(QStringLiteral("deleteType"), Tr("Delete this type"), false);

    IfcFamilyType old;
    const auto typed = [&]() { // What is in the fields
        IfcFamilyType type = old;
        type.typeName = TextOf(name);
        type.fireRating = TextOf(fire);
        type.unitCostPerM3 = cost->value();
        for (const auto& [key, box] : glass) {
            if (box->value() > 0.0) {
                type.properties[key] = QString::number(box->value(), 'g', 6).toStdString();
            } else {
                type.properties.erase(key);
            }
        }
        if (!bim::HasLayers(type.category)) {
            type.materialName = TextOf(material);
            type.defaultWidthOrThicknessM = Meters(width);
            type.defaultHeightOrDepthM = Meters(height);
            return type;
        }
        bim::SetLayers(type, layers.Layers());
        if (type.layers.size() == 1) {
            type.layers.clear(); // One material alone is no layer.
        }
        return type;
    };
    const auto tell = [&]() {
        const auto type = typed();
        QStringList facts;
        if (bim::HasLayers(type.category)) {
            facts << Tr("%1 thick.").arg(viewport::LengthText(type.defaultWidthOrThicknessM * kMm, panel.Unit()));
            const double resistance = bim::HeatResistanceOf(layers.Layers());
            facts << (resistance > 0.0 ? Tr("Thermal resistance %1 m²K/W.").arg(resistance, 0, 'f', 2) : Tr("The thermal resistance is unknown, because a material has no value for it."));
            facts << (type.category == IfcElementType::Wall ? Tr("The first layer is on the left of the wall, seen from its start.") : Tr("The first layer is on top."));
        }
        if (!old.typeId.empty()) {
            facts << Tr("%1 parts have this type and change with it.").arg(bim::PartsOfType(building, old.typeId));
        }
        panel.SetHint(facts.join(QLatin1Char(' ')));
    };
    const auto show = [&]() {
        const auto kind = kKinds[static_cast<std::size_t>(std::max(0, kinds->currentIndex()))];
        const auto known = building.FindFamilyType(types.Id());
        old = known ? *known : Starter(kind);
        const bool isLayered = bim::HasLayers(kind);
        {
            const std::array<QSignalBlocker, 10> quiet{QSignalBlocker(loss), QSignalBlocker(sun), QSignalBlocker(light), QSignalBlocker(name), QSignalBlocker(material), QSignalBlocker(width), QSignalBlocker(height),
                                                      QSignalBlocker(fire), QSignalBlocker(cost), QSignalBlocker(removes)};
            name->setText(known ? QString::fromStdString(old.typeName) : Tr("%1 type %2").arg(Tr(bim::KindName(kind))).arg(types.Box()->count()));
            material->setText(QString::fromStdString(old.materialName));
            width->setValue(old.defaultWidthOrThicknessM * kMm);
            height->setValue(old.defaultHeightOrDepthM * kMm);
            fire->setText(QString::fromStdString(old.fireRating));
            cost->setValue(old.unitCostPerM3);
            for (const auto& [key, box] : glass) {
                const auto own = old.properties.find(key);
                box->setValue(own == old.properties.end() ? 0.0 : bim::NumberOr(own->second, 0.0));
            }
            removes->setChecked(false);
        }
        layers.Set(old.layers.empty() ? std::vector<TypeLayer>{{old.materialName, old.defaultWidthOrThicknessM}} : old.layers);
        layers.SetShown(isLayered);
        const bool isGlass = kind == IfcElementType::Window || kind == IfcElementType::CurtainWall;
        panel.SetShown(loss, isGlass || kind == IfcElementType::Door);
        panel.SetShown(sun, isGlass);
        panel.SetShown(light, isGlass);
        panel.SetShown(material, !isLayered);
        panel.SetShown(width, !isLayered);
        panel.SetShown(height, !isLayered);
        panel.SetShown(removes, known && bim::PartsOfType(building, old.typeId) == 0);
        tell();
        panel.FitSoon();
    };
    QObject::connect(types.Box(), &QComboBox::currentIndexChanged, &panel, show);
    QObject::connect(kinds, &QComboBox::currentIndexChanged, &panel, [&]() { types.SetKind(kKinds[static_cast<std::size_t>(std::max(0, kinds->currentIndex()))]); });
    QObject::connect(&panel, &ParameterDialog::ValueChanged, &panel, tell);
    const auto first = building.FindFamilyType(typeId);
    const auto at = first ? std::find(kKinds.begin(), kKinds.end(), first->category) : kKinds.end();
    if (at != kKinds.end()) {
        const QSignalBlocker quiet(kinds);
        kinds->setCurrentIndex(static_cast<int>(at - kKinds.begin()));
    }
    types.SetKind(at != kKinds.end() ? *at : kKinds.front());
    types.Select(typeId);
    show();

    std::string none;
    return Run(panel, building, none, [&](IfcDocument& made) {
        auto type = typed();
        if (removes->isChecked() && !type.typeId.empty()) {
            const auto removed = bim::RemoveType(made, type.typeId);
            return removed ? Made::Success({}) : Made::Failure(removed.error);
        }
        const bool isTaken = std::any_of(made.FamilyTypes().begin(), made.FamilyTypes().end(), [&](const auto& each) {
            return each.typeId != type.typeId && each.category == type.category && each.familyName == type.familyName && each.typeName == type.typeName;
        });
        if (isTaken) {
            return Made::Failure(Tr("There is a type with this name already.").toStdString());
        }
        if (type.typeId.empty()) {
            type.typeId = bim::NewTypeId(made);
        }
        const auto stored = bim::StoreType(made, type);
        return stored ? Made::Success(type.typeId) : Made::Failure(stored.error);
    });
}

} // namespace spark3d::ui::desktop
