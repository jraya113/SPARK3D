#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "material_catalog.hpp"
#include "materials_window.hpp"

#include <QComboBox>
#include <QSignalBlocker>

#include <algorithm>
#include <numeric>

namespace spark3d::ui::desktop {

namespace {

constexpr const char* kMaterial = "material";
constexpr const char* kMaterialData = "materialData"; // The values of a material that is not in the library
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
    } else if (const auto material = FindMaterial(name)) {
        SetMaterial(*material);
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

    {
        const QSignalBlocker quiet(appearanceCombo_);
        appearanceCombo_->clear();
        for (const auto& option : AppearancesFor(material)) {
            appearanceCombo_->addItem(option.label, option.id);
        }
        appearanceCombo_->setCurrentIndex(0);
        activeAppearanceId_ = appearanceCombo_->currentData().toString();
    }
    if (viewport_) {
        viewport_->ApplyAppearancePreset(activeAppearanceId_.toStdString());
    }
    if (activeDocTab_) {
        UpdateDocumentTitle(); // Not while the window is being built
        RefreshDrawing();
    }
    emit StatusMessage(tr("Material: %1 (%2 kg/m³), appearance: %3")
                           .arg(activeMaterialName_, NumberText(activeMaterialDensityKgM3_), appearanceCombo_->currentText()));
}

void DesktopWorkspace::OnShowMaterials() {
    const auto bodies = session_.ListBodies();
    const double volume =
        std::accumulate(bodies.begin(), bodies.end(), 0.0, [](double sum, const auto& body) { return sum + body.volume; });
    MaterialsWindow window(activeMaterial_, volume, this);
    window.OnAssign([this](const materials::Material& material) { SetMaterial(material); });
    window.exec();
    FillMaterialChoice(); // The favorites can have changed.
}

void DesktopWorkspace::StoreMaterial(document::DocumentState& state) const {
    state.properties[kMaterial] = activeMaterial_.name;
    state.properties[kAppearance] = activeAppearanceId_.toStdString();
    if (const auto* known = materials::Find(activeMaterial_.name); !known || *known != activeMaterial_) {
        state.properties[kMaterialData] = materials::WriteCsv({&activeMaterial_, 1});
    }
}

QString DesktopWorkspace::RestoreMaterial(const document::DocumentState& state) {
    const auto property = [&state](const char* name) {
        const auto it = state.properties.find(name);
        return it == state.properties.end() ? std::string() : it->second;
    };
    const std::string name = property(kMaterial);
    documentMaterial_.reset();
    for (auto& material : materials::ReadCsv(property(kMaterialData))) {
        if (material.name == name) {
            documentMaterial_ = std::move(material);
        }
    }
    auto material = documentMaterial_;
    if (!material && !name.empty()) {
        material = FindMaterial(QString::fromStdString(name));
    }
    const bool isUnknown = !material && !name.empty();
    SetMaterial(material ? *material : *materials::Find("Generic"));
    if (const auto finish = property(kAppearance); !finish.empty()) {
        if (const int index = appearanceCombo_->findData(QString::fromStdString(finish)); index >= 0) {
            appearanceCombo_->setCurrentIndex(index);
        }
    }
    FillMaterialChoice(); // Without the material of the last document
    return isUnknown ? QString::fromStdString(name) : QString();
}

} // namespace spark3d::ui::desktop
