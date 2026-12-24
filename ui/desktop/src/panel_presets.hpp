#pragma once

#include <QString>
#include <QWidget>

class QComboBox;
class QToolButton;

namespace spark3d::ui::desktop {

class ParameterDialog;

/// The line at the top of a command panel with the settings that the user has kept for this command:
/// numbers, choices and check marks, but nothing that belongs to one model. The settings that were
/// accepted last are always there too.
class PresetRow final : public QWidget {
    Q_OBJECT

public:
    /// `command` names the kind of panel, so that every command has presets of its own.
    PresetRow(ParameterDialog& panel, QString command);

    /// Keeps what the panel holds now under this name, in place of an earlier preset.
    void Save(const QString& name);
    /// Forgets the preset that is chosen.
    void Remove();

private:
    void List(const QString& chosen);
    void Apply(int index);
    void AskForName();

    ParameterDialog& panel_;
    QString command_;
    QComboBox* list_ = nullptr;
    QToolButton* remove_ = nullptr;
};

/// Lets a new panel of this command begin with what the panel before it held, when the user asked for
/// another one with "+". Where it goes is not taken along.
void KeepWhenRepeated(ParameterDialog& panel, const QString& command);

} // namespace spark3d::ui::desktop
