#pragma once

#include "spark3d/materials/material_library.hpp"

#include <QDialog>
#include <QStringList>

#include <functional>
#include <optional>
#include <vector>

class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSplitter;
class QTableWidget;
class QVBoxLayout;

namespace spark3d::ui::desktop {

/// Shows every material with its properties, and lets the user choose one and make own ones.
class MaterialsWindow : public QDialog {
    Q_OBJECT
public:
    /// `current` is the material of the document. It is listed even when it is only in the document.
    MaterialsWindow(const materials::Material& current, double modelVolumeMm3, QWidget* parent);

    /// Called when the user gives the document a material.
    void OnAssign(std::function<void(const materials::Material&)> assign) { assign_ = std::move(assign); }

private:
    void AddDetails(QSplitter* parts);
    void AddButtons(QVBoxLayout* layout);
    void Load();
    void FillCategories();
    void FillTable();
    void ShowSelected();
    void Select(const QString& name);
    [[nodiscard]] const materials::Material* Selected() const;
    [[nodiscard]] bool IsOwn(const materials::Material& material) const;
    /// Asks for the values and saves them. `replaces` is the name of the own material that changes.
    void Edit(materials::Material material, const QString& replaces);
    void DeleteSelected();
    void ToggleFavorite();
    void Assign();

    std::vector<materials::Material> own_;
    std::vector<materials::Material> shown_; // Own ones first, then the library
    QStringList favorites_;
    materials::Material current_;
    double volumeMm3_ = 0.0;
    std::function<void(const materials::Material&)> assign_;

    QLineEdit* search_ = nullptr;
    QListWidget* categories_ = nullptr;
    QTableWidget* table_ = nullptr;
    QLabel* count_ = nullptr;
    QLabel* name_ = nullptr;
    QLabel* about_ = nullptr;
    QTableWidget* values_ = nullptr;
    QPushButton* favorite_ = nullptr;
    QPushButton* copy_ = nullptr;
    QPushButton* edit_ = nullptr;
    QPushButton* delete_ = nullptr;
    QPushButton* assignButton_ = nullptr;
};

/// Lets the user type the values of a material. Empty when it was cancelled. `problemWith` says
/// what is wrong beyond the values themselves, such as a name that is taken.
[[nodiscard]] std::optional<materials::Material> EditMaterial(materials::Material material,
                                                              const std::function<QString(const materials::Material&)>& problemWith,
                                                              QWidget* parent);

} // namespace spark3d::ui::desktop
