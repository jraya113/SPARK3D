#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "material_catalog.hpp"
#include "materials_window.hpp"

#include <QComboBox>
#include <QSignalBlocker>

#include <algorithm>
#include <numeric>

namespace spark3d::ui::desktop {

namespace {

constexpr const char* kAppearance = "appearance";
constexpr const char* kAllMaterials = "all";

} // namespace

void DesktopWorkspace::FillMaterialChoice() {
    const QSignalBlocker quiet(materialCombo_);
    materialCombo_->clear();
    materialCombo_->addItems(FavoriteMaterials());
    for (const auto& name : {documentMaterial_ ? QString::fromStdString(documentMaterial_->name) : QString(), activeMaterialName_}) {
        if (!name.isEmpty() && materialCombo_->findText(name) < 0) {
            materialCombo_->addItem(name);
        }
    }
    materialCombo_->insertSeparator(materialCombo_->count());
    materialCombo_->addItem(tr("All Materials..."), QLatin1String(kAllMaterials));
    materialCombo_->setCurrentIndex(materialCombo_->findText(activeMaterialName_));
}

void DesktopWorkspace::OnMaterialChanged(int index) {
    if (index < 0) {
        return;
    }
    if (materialCombo_->itemData(index).toString() == QLatin1String(kAllMaterials)) {
        {
            const QSignalBlocker quiet(materialCombo_);
            materialCombo_->setCurrentIndex(materialCombo_->findText(activeMaterialName_));
        }
        // Once the list has closed
        QMetaObject::invokeMethod(this, &DesktopWorkspace::OnShowMaterials, Qt::QueuedConnection);
        return;
    }
    const QString name = materialCombo_->itemText(index);
    if (name == activeMaterialName_) {
        return;
    }
    if (documentMaterial_ && name.toStdString() == documentMaterial_->name) {
        SetMaterial(*documentMaterial_);
        KeepMaterialInConfiguration();
    } else if (const auto material = FindMaterial(name)) {
        SetMaterial(*material);
        KeepMaterialInConfiguration();
    } else {
        QMetaObject::invokeMethod(this, &DesktopWorkspace::FillMaterialChoice, Qt::QueuedConnection); // A favorite that is gone
    }
}

void DesktopWorkspace::SetMaterial(const materials::Material& material) {
    if (documentMaterial_ && documentMaterial_->name == material.name) {
        documentMaterial_ = material;
    }
    activeMaterial_ = material;
    activeMaterialName_ = QString::fromStdString(material.name);
    activeMaterialDensityKgM3_ = material.density;
    if (const int index = materialCombo_->findText(activeMaterialName_); index >= 0) {
        // The list stays as it is, because this can be its answer to a click.
        const QSignalBlocker quiet(materialCombo_);
        materialCombo_->setCurrentIndex(index);
    } else {
        FillMaterialChoice();
    }

    activeAppearanceId_.clear(); // The usual one
    ShowAppearance();
    if (activeDocTab_) {
        UpdateDocumentTitle(); // Not while the window is being built
        RefreshDrawing();
        RefreshRender();
        ShowCenterOfMass();
    }
    emit StatusMessage(tr("Material: %1 (%2 kg/m³), appearance: %3")
                           .arg(activeMaterialName_, NumberText(activeMaterialDensityKgM3_), appearanceCombo_->currentText()));
}

void DesktopWorkspace::ShowAppearance() {
    const QSignalBlocker quiet(appearanceCombo_);
    appearanceCombo_->clear();
    for (const auto& option : AppearancesFor(activeMaterial_)) {
        appearanceCombo_->addItem(option.label, option.id);
    }
    appearanceCombo_->setCurrentIndex(std::max(0, appearanceCombo_->findData(activeAppearanceId_)));
    activeAppearanceId_ = appearanceCombo_->currentData().toString();
    if (viewport_) {
        viewport_->ApplyAppearancePreset(activeAppearanceId_.toStdString());
    }
}

void DesktopWorkspace::ShowMaterial() {
    activeMaterialName_ = QString::fromStdString(activeMaterial_.name);
    activeMaterialDensityKgM3_ = activeMaterial_.density;
    FillMaterialChoice();
    ShowAppearance();
}

void DesktopWorkspace::OnShowMaterials() {
    const auto bodies = session_.ListBodies();
    const double volume =
        std::accumulate(bodies.begin(), bodies.end(), 0.0, [](double sum, const auto& body) { return sum + body.volume; });
    MaterialsWindow window(activeMaterial_, volume, this);
    window.OnAssign([this](const materials::Material& material) {
        SetMaterial(material);
        KeepMaterialInConfiguration();
    });
    window.exec();
    FillMaterialChoice(); // The favorites can have changed.
}

void DesktopWorkspace::StoreMaterial(document::DocumentState& state) const {
    state.properties[kMaterialKey] = activeMaterial_.name;
    state.properties[kAppearance] = activeAppearanceId_.toStdString();
    // Also those of the library, so that the document keeps the numbers it was designed with when a
    // later version of the library has others.
    std::vector<materials::Material> used{activeMaterial_};
    std::vector<std::string> names;
    for (const auto& [body, name] : document::BodyMaterials(state.records)) {
        names.push_back(name);
    }
    for (const auto& row : state.configurations.rows) {
        if (const auto cell = row.properties.find(document::kMaterialColumn); cell != row.properties.end()) {
            names.push_back(cell->second);
        }
    }
    for (const auto& name : names) {
        const auto same = [&name](const auto& other) { return other.name == name; };
        if (const auto material = MaterialNamed(name); material.name == name && std::none_of(used.begin(), used.end(), same)) {
            used.push_back(material);
        }
    }
    state.properties[kMaterialDataKey] = materials::WriteCsv(used);
}

void DesktopWorkspace::FollowConfiguration() {
    const auto table = session_.Configurations();
    const auto* row = table.Find(table.active);
    if (!row) {
        return;
    }
    const auto cell = [row](const char* column) {
        const auto found = row->properties.find(column);
        return found == row->properties.end() ? std::string() : found->second;
    };
    if (const auto name = cell(document::kMaterialColumn); !name.empty() && name != activeMaterial_.name) {
        SetMaterial(MaterialNamed(name));
    }
    if (const auto finish = QString::fromStdString(cell(document::kAppearanceColumn)); !finish.isEmpty() && finish != activeAppearanceId_) {
        const QSignalBlocker quiet(appearanceCombo_);
        activeAppearanceId_ = finish;
        ShowAppearance();
    }
}

void DesktopWorkspace::KeepMaterialInConfiguration() {
    auto table = session_.Configurations();
    auto* row = table.Find(table.active);
    if (!row || table.properties.empty()) {
        return;
    }
    for (const auto& column : table.properties) {
        if (document::IsLookColumn(column)) {
            row->properties[column] = column == document::kMaterialColumn ? activeMaterial_.name : activeAppearanceId_.toStdString();
        }
    }
    if (table == session_.Configurations()) {
        return;
    }
    // Not within the click on a list that the document fills again.
    QMetaObject::invokeMethod(this, [this, table]() { Report(session_.SetConfigurations(table), tr("Changed %1.").arg(QString::fromStdString(table.active))); },
                              Qt::QueuedConnection);
}

QString DesktopWorkspace::RestoreMaterial(const document::DocumentState& state) {
    const auto property = [&state](const char* name) {
        const auto it = state.properties.find(name);
        return it == state.properties.end() ? std::string() : it->second;
    };
    const std::string name = property(kMaterialKey);
    documentMaterial_ = MaterialInside(state.properties);
    materialsInFile_ = materials::ReadCsv(property(kMaterialDataKey));
    const auto material = MaterialOf(state.properties);
    const bool isUnknown = !material && !name.empty();
    SetMaterial(material ? *material : *materials::Find("Generic"));
    if (const auto finish = property(kAppearance); !finish.empty()) {
        if (const int index = appearanceCombo_->findData(QString::fromStdString(finish)); index >= 0) {
            appearanceCombo_->setCurrentIndex(index);
        }
    }
    FollowConfiguration();
    FillMaterialChoice(); // Without the material of the last document
    return isUnknown ? QString::fromStdString(name) : QString();
}

} // namespace spark3d::ui::desktop
