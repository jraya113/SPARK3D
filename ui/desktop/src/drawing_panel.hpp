#pragma once

#include "parameter_dialog.hpp"
#include "spark3d/drawing/sheet_graphics.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QComboBox>

#include <optional>
#include <string>
#include <utility>
#include <vector>

// What several panels of the Drawing tab share.
namespace spark3d::ui::desktop {

/// The key of the drawing in the properties of a document
inline constexpr const char* kDrawingProperty = "drawing";
/// The key of the exploded view there
inline constexpr const char* kExplodedProperty = "explodedView";

/// Shows progress until no view is being worked out. False when the user cancels.
[[nodiscard]] bool WaitForViews(const drawing::Model& model, QWidget* parent);

/// A list of the usual scales in which another one can be typed. `first` comes before them.
inline QComboBox* AddScale(ParameterDialog& panel, const QString& first) {
    QStringList names;
    if (!first.isEmpty()) {
        names << first;
    }
    for (const double scale : drawing::kScales) {
        names << QString::fromStdString(drawing::ScaleText(scale));
    }
    auto* choice = panel.AddChoice(QStringLiteral("scale"), DesktopWorkspace::tr("Scale:"), names);
    choice->setEditable(true);
    choice->setInsertPolicy(QComboBox::NoInsert);
    QObject::connect(choice, &QComboBox::editTextChanged, &panel, &ParameterDialog::ValueChanged);
    return choice;
}

/// The styles of a drawing by ID and name. It is hidden while there is only one.
inline QComboBox* AddStyleChoice(ParameterDialog& panel, const std::vector<std::pair<int, std::string>>& styles, int current) {
    QStringList names;
    int now = 0; // Also for a style that is gone
    for (const auto& [id, name] : styles) {
        now = id == current ? static_cast<int>(names.size()) : now;
        names << QString::fromStdString(name);
    }
    auto* choice = panel.AddChoice(QStringLiteral("style"), DesktopWorkspace::tr("Style:"), names);
    for (std::size_t i = 0; i < styles.size(); ++i) {
        choice->setItemData(static_cast<int>(i), i == 0 ? 0 : styles[i].first); // 0 stands for the first one, whichever that is.
    }
    choice->setCurrentIndex(now);
    panel.SetShown(choice, styles.size() > 1);
    return choice;
}

inline std::optional<double> ScaleOf(const QComboBox* choice) {
    return drawing::ParseScale(choice->currentText().trimmed().toStdString());
}

inline QString ScaleHelp() {
    return DesktopWorkspace::tr("Write the scale as 1:2 or 5:1.");
}

} // namespace spark3d::ui::desktop
