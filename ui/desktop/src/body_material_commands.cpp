#include "choice_search.hpp"
#include "material_catalog.hpp"
#include "parameter_dialog.hpp"
#include "picture_file.hpp"

#include "spark3d/document/representations.hpp"
#include "spark3d/document/body_materials.hpp"
#include "spark3d/document/decals.hpp"
#include "spark3d/document/finishes.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QToolButton>
#include <QCheckBox>
#include <QColor>
#include <QComboBox>
#include <QLabel>

#include <algorithm>
#include <set>

namespace spark3d::ui::desktop {

using viewport::SelectionInfo;
using viewport::SelectionKind;

namespace {

constexpr std::array<double, 3> kWeldColor{0.85, 0.68, 0.36}; // Until the user picks another one

/// The bodies of what is selected, each one once.
std::vector<SelectionInfo> BodiesOf(const std::vector<SelectionInfo>& items) {
    std::vector<SelectionInfo> out;
    for (const auto& item : items) {
        const auto same = [&item](const SelectionInfo& other) { return other.bodyId == item.bodyId; };
        if (!item.bodyId.empty() && std::none_of(out.begin(), out.end(), same)) {
            out.push_back({SelectionKind::Body, item.bodyId, {}, -1, item.bodyId});
        }
    }
    return out;
}

std::vector<std::string> IdsOf(const std::vector<SelectionInfo>& bodies) {
    std::vector<std::string> out;
    for (const auto& body : bodies) {
        out.push_back(body.bodyId);
    }
    return out;
}

/// kg·mm², or g·mm² for small parts
QString InertiaText(double value) {
    return value < 0.1 ? DesktopWorkspace::tr("%1 g·mm²").arg(NumberText(value * 1000.0))
                       : DesktopWorkspace::tr("%1 kg·mm²").arg(NumberText(value));
}

} // namespace

materials::Material DesktopWorkspace::MaterialNamed(const std::string& name) const {
    if (name == activeMaterial_.name) {
        return activeMaterial_;
    }
    for (const auto& material : materialsInFile_) {
        if (material.name == name) {
            return material;
        }
    }
    const auto known = FindMaterial(QString::fromStdString(name));
    return known ? *known : *materials::Find("Generic");
}

materials::Material DesktopWorkspace::MaterialOfBody(const std::string& bodyId) const {
    const auto features = session_.ListFeatures();
    if (const auto placed = document::ComponentOfBody(features, bodyId); placed.component && placed.component->component) {
        const auto& part = *placed.component->component;
        auto material = MaterialOf(part.properties).value_or(*materials::Find("Generic"));
        material.density = document::DensityOfPart(part, material.density); // Masses, motion and studies take it from here.
        return material;
    }
    const auto own = document::BodyMaterials(session_);
    const auto found = own.find(bodyId);
    return found == own.end() ? activeMaterial_ : MaterialNamed(found->second);
}

void DesktopWorkspace::OnBodyMaterial() {
    if (!RequireBodies()) {
        return;
    }
    ParameterDialog panel(tr("Body Material"), this);
    PickField wanted;
    wanted.request = tr("Select one or more bodies");
    wanted.kinds = {SelectionKind::Body};
    wanted.many = wanted.manyBodies = true;
    auto* field = panel.AddPickField(QStringLiteral("bodies"), tr("Bodies:"), wanted);

    std::set<QString> names;
    for (const auto& material : materials::Library()) {
        names.insert(QString::fromStdString(material.name));
    }
    for (const auto& material : OwnMaterials()) {
        names.insert(QString::fromStdString(material.name));
    }
    for (const auto& material : materialsInFile_) {
        names.insert(QString::fromStdString(material.name));
    }
    QStringList choices{tr("Like the document (%1)").arg(activeMaterialName_)};
    choices.append(QStringList(names.begin(), names.end()));
    auto* choice = panel.AddChoice(QStringLiteral("material"), tr("Material:"), choices);
    SearchWhileTyping(*choice);
    choice->setToolTip(tr("Type a part of a name, such as PETG, to search all materials"));
    choice->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    choice->setMinimumContentsLength(18);

    connect(&panel, &ParameterDialog::FieldActivated, this, [this, &panel]() { ShowPickField(*panel.ActiveField()); });
    if (const auto bodies = BodiesOf(selectedItems_); !bodies.empty()) {
        panel.SetItems(field, bodies);
        const auto own = document::BodyMaterials(session_);
        if (const auto found = own.find(bodies.back().bodyId); found != own.end()) {
            choice->setCurrentIndex(std::max(0, choice->findText(QString::fromStdString(MaterialNamed(found->second).name), Qt::MatchExactly)));
        }
    }
    panel.Activate(field);
    panel.SetCheck([choice]() {
        const int found = choice->findText(choice->currentText().trimmed(), Qt::MatchFixedString);
        if (found < 0) {
            return tr("There is no material with this name. Type a part of a name and choose one from the list.");
        }
        choice->setCurrentIndex(found);
        return QString();
    });
    const bool accepted = panel.Run();
    const auto bodies = IdsOf(field->items);
    ResetPicking();
    if (!accepted) {
        return;
    }
    const std::string name = choice->currentIndex() > 0 ? choice->currentText().toStdString() : std::string();
    if (!name.empty() && std::none_of(materialsInFile_.begin(), materialsInFile_.end(), [&name](const auto& m) { return m.name == name; })) {
        materialsInFile_.push_back(MaterialNamed(name)); // Its values go into the file.
    }
    Report(document::SetBodyMaterials(session_, bodies, name),
           name.empty() ? tr("%n body(ies) have the material of the document.", nullptr, static_cast<int>(bodies.size()))
                        : tr("%n body(ies) are made of %1 now.", nullptr, static_cast<int>(bodies.size())).arg(QString::fromStdString(name)));
}

std::map<std::string, std::array<double, 3>> DesktopWorkspace::ShownColors() const {
    auto colors = document::ReadBrowserNotes(session_).bodyColors;
    const auto representations = document::ReadRepresentations(session_);
    if (const auto* view = representations.ActiveView()) {
        for (const auto& [body, color] : view->bodyColors) {
            colors[body] = color;
        }
    }
    return colors;
}

void DesktopWorkspace::ShowBodyLooks() {
    std::vector<viewport::BodyLook> looks;
    if (partColors_) {
        looks = PartColors();
    } else {
        for (const auto& [body, name] : document::BodyMaterials(session_)) {
            looks.push_back({body, AppearancesFor(MaterialNamed(name)).front().id.toStdString()});
        }
        const auto features = session_.ListFeatures();
        for (const auto& body : session_.ListBodies()) {
            const auto* placed = document::ComponentOfBody(features, body.id).component;
            if (!placed || !placed->component || !placed->component->hasVersionLook) {
                continue;
            }
            const auto& properties = placed->component->properties;
            const auto finish = properties.find(document::kAppearanceColumn);
            looks.push_back({body.id, finish != properties.end() ? finish->second
                                                                 : AppearancesFor(MaterialOfBody(body.id)).front().id.toStdString()});
        }
    }
    if (!partColors_) {
        auto colors = ShownColors();
        for (const auto& f : session_.ListFeatures()) {
            if (f.type == document::FeatureType::Weld) {
                colors.try_emplace(f.outputBodyId, kWeldColor);
            }
        }
        for (const auto& [body, color] : colors) {
            std::erase_if(looks, [&, id = body](const auto& look) { return look.bodyId == id; });
            looks.push_back({body, {}, color});
        }
        for (const auto& finish : document::FinishesOf(session_)) {
            const QColor color = QColor::fromRgb(static_cast<QRgb>(finish.color));
            auto look = std::find_if(looks.begin(), looks.end(), [&](const auto& each) { return each.bodyId == finish.bodyId; });
            if (look == looks.end()) {
                look = looks.insert(looks.end(), {finish.bodyId, {}});
            }
            for (const int face : finish.faces) {
                look->faces[face] = {color.redF(), color.greenF(), color.blueF()};
            }
        }
    }
    if (!partColors_) {
        auto decals = document::DecalsOf(session_);
        if (previewedDecal_) {
            const auto old = std::find_if(decals.begin(), decals.end(), [this](const auto& each) {
                return !each.featureId.empty() && each.featureId == previewedDecal_->featureId;
            });
            if (old != decals.end()) {
                *old = *previewedDecal_;
            } else {
                decals.push_back(*previewedDecal_);
            }
        }
        if (!decalImages_) {
            decalImages_ = std::make_shared<DecalImages>();
        }
        for (const auto& decal : decals) {
            const auto image = decal.faces.empty() ? nullptr : decalImages_->Of(decal.picture);
            if (!image) {
                continue;
            }
            auto look = std::find_if(looks.begin(), looks.end(), [&](const auto& each) { return each.bodyId == decal.bodyId; });
            if (look == looks.end()) {
                look = looks.insert(looks.end(), {decal.bodyId, {}});
            }
            look->decals.push_back({decal.place, decal.opacity, decal.faces, image});
        }
    }
    if (decalImages_) {
        decalImages_->Tidy();
    }
    if (auto* button = findChild<QToolButton*>(QStringLiteral("partColorsButton"))) {
        button->setChecked(partColors_);
    }
    if (viewport_ && looks != bodyLooks_) {
        viewport_->SetBodyLooks(looks);
    }
    bodyLooks_ = std::move(looks);
}

kernel::Result<document::MassReport> DesktopWorkspace::MassOfBodies(const std::vector<std::string>& bodyIds) const {
    return document::MassOf(session_, bodyIds, [this](const std::string& body) { return MaterialOfBody(body).density; });
}

void DesktopWorkspace::ShowCenterOfMass() {
    std::optional<kernel::Vec3> center;
    if (showsCenterOfMass_) {
        std::vector<std::string> all;
        for (const auto& body : session_.ListBodies()) {
            all.push_back(body.id);
        }
        if (const auto mass = MassOfBodies(all)) {
            center = mass.value.center;
        }
    }
    if (viewport_ && (center || viewport_->CenterMark())) {
        viewport_->SetCenterMark(center);
    }
}

void DesktopWorkspace::OnMassProperties() {
    if (!RequireBodies()) {
        return;
    }
    ParameterDialog panel(tr("Mass Properties"), this);
    PickField wanted;
    wanted.request = tr("All bodies");
    wanted.kinds = {SelectionKind::Body};
    wanted.many = wanted.manyBodies = wanted.optional = true;
    auto* field = panel.AddPickField(QStringLiteral("bodies"), tr("Bodies:"), wanted);
    auto* keep = panel.AddCheck(QStringLiteral("keepCenter"), tr("Keep the center of mass in the view"), showsCenterOfMass_);
    panel.SetSection(ParameterDialog::Section::Output);
    auto* note = panel.AddNote(QStringLiteral("massProperties"));
    note->setTextInteractionFlags(Qt::TextSelectableByMouse);
    const auto show = [this, field, note]() {
        auto bodies = IdsOf(field->items);
        if (bodies.empty()) {
            for (const auto& body : session_.ListBodies()) {
                bodies.push_back(body.id);
            }
        }
        const auto mass = MassOfBodies(bodies);
        if (viewport_) {
            viewport_->SetCenterMark(mass ? std::optional(mass.value.center) : std::nullopt);
        }
        if (!mass) {
            note->setText(QString::fromStdString(mass.error));
            return;
        }
        std::set<QString> names;
        for (const auto& body : bodies) {
            names.insert(QString::fromStdString(MaterialOfBody(body).name));
        }
        const auto& m = mass.value;
        QStringList lines{
            m.kg < 0.1 ? tr("Mass: %1 g").arg(NumberText(m.kg * 1000.0)) : tr("Mass: %1 kg").arg(NumberText(m.kg)),
            tr("Material: %1").arg(QStringList(names.begin(), names.end()).join(QStringLiteral(", "))),
            tr("Volume: %1").arg(viewport::VolumeText(m.volume, Unit())),
            tr("Surface: %1").arg(viewport::AreaText(m.area, Unit())),
            tr("Center of mass:"),
            tr("  X %1, Y %2, Z %3")
                .arg(viewport::LengthText(m.center.x, Unit()), viewport::LengthText(m.center.y, Unit()), viewport::LengthText(m.center.z, Unit())),
            tr("Moments of inertia around it:"),
            tr("  around X: %1").arg(InertiaText(m.inertia[0])),
            tr("  around Y: %1").arg(InertiaText(m.inertia[1])),
            tr("  around Z: %1").arg(InertiaText(m.inertia[2])),
            tr("  smallest: %1").arg(InertiaText(m.principal[0])),
            tr("  largest: %1").arg(InertiaText(m.principal[2])),
        };
        if (!m.withoutMass.empty()) {
            lines << tr("%n body(ies) without a closed volume are left out.", nullptr, static_cast<int>(m.withoutMass.size()));
        }
        note->setText(lines.join(QLatin1Char('\n')));
    };
    connect(&panel, &ParameterDialog::ValueChanged, note, show);
    connect(&panel, &ParameterDialog::FieldActivated, this, [this, &panel]() { ShowPickField(*panel.ActiveField()); });
    if (const auto bodies = BodiesOf(selectedItems_); !bodies.empty()) {
        panel.SetItems(field, bodies);
    }
    panel.Activate(field);
    show();
    if (panel.Run()) {
        showsCenterOfMass_ = keep->isChecked();
    }
    ShowCenterOfMass();
    ResetPicking();
}

} // namespace spark3d::ui::desktop
