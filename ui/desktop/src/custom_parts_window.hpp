#pragma once

#include "spark3d/document/custom_parts.hpp"

#include <QDialog>
#include <QString>
#include <QStringList>

#include <optional>
#include <vector>

class QLabel;
class QPushButton;
class QTreeWidget;

namespace spark3d::ui::desktop {

class DesktopWorkspace;

/// The user's own parts of the Content Center, by the process that makes them: adds, changes and removes them.
class CustomPartsWindow final : public QDialog {
    Q_OBJECT

public:
    explicit CustomPartsWindow(DesktopWorkspace& workspace);

private:
    void AddButtons();
    /// Reads the list again and selects the part with this file.
    void Load(const std::string& file = {});
    void ShowButtons();
    [[nodiscard]] const document::CustomPart* Chosen() const;
    /// The processes to offer: usual ones and those in use
    [[nodiscard]] QStringList Processes() const;
    void Tell(const QString& message);

    void AddOpenPart();
    void AddFiles();
    void Edit();
    void Remove();
    void Place();
    void Open();
    void ChooseFolder();
    /// Asks before it replaces a part with the same name. Gives why the part was not added, or nothing. No text at all when the user
    /// changed their mind.
    [[nodiscard]] std::optional<QString> Add(document::DocumentState state, const document::CustomPart& part,
                                             const std::optional<materials::Material>& material);

    DesktopWorkspace& workspace_;
    std::vector<document::CustomPart> parts_;
    QTreeWidget* list_ = nullptr;
    QLabel* place_ = nullptr;
    QLabel* message_ = nullptr;
    QPushButton* addOpen_ = nullptr;
    std::vector<QPushButton*> forOne_; // Need a chosen part
};

} // namespace spark3d::ui::desktop
