#pragma once

#include "parameter_dialog.hpp"
#include "spark3d/drawing/sheet_graphics.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QComboBox>

#include <optional>

// What several panels of the Drawing tab share.
namespace spark3d::ui::desktop {

/// The key of the drawing in the properties of a document
inline constexpr const char* kDrawingProperty = "drawing";
/// The key of the exploded view there
inline constexpr const char* kExplodedProperty = "explodedView";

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

inline std::optional<double> ScaleOf(const QComboBox* choice) {
    return drawing::ParseScale(choice->currentText().trimmed().toStdString());
}

inline QString ScaleHelp() {
    return DesktopWorkspace::tr("Write the scale as 1:2 or 5:1.");
}

} // namespace spark3d::ui::desktop
