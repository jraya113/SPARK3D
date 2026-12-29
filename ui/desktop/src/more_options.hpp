#pragma once

#include "spark3d/document/document_types.hpp"

#include <QStringList>

#include <map>

class QPushButton;
class QWidget;

namespace spark3d::ui::desktop {

class ParameterDialog;

/// The inputs of a new feature that are seldom needed.
[[nodiscard]] QStringList RareInputsOf(document::FeatureType type);

/// Keeps seldom used inputs of one panel behind a button, "More Options".
class MoreOptions {
public:
    /// Whether panels fold those inputs away at all.
    static void SetFolding(bool on);
    [[nodiscard]] static bool IsFolding();

    /// Hides the inputs with these object names until the user asks for them. Call it when all
    /// inputs have been added. Names that the panel does not have are left out.
    void Fold(ParameterDialog& panel, const QStringList& names);
    /// True while the input is folded away. It then remembers whether the panel wants to show it.
    [[nodiscard]] bool Holds(QWidget* input, bool shown);

private:
    void Open(ParameterDialog& panel);

    std::map<QWidget*, bool> held_;
    QPushButton* button_ = nullptr;
};

} // namespace spark3d::ui::desktop
