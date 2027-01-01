#pragma once

#include "spark3d/electronics/plc_examples.hpp"

#include <QDialog>

#include <string>
#include <vector>

class QLabel;
class QPushButton;
class QTimer;

namespace spark3d::ui::desktop {

class CodeEditor;

/// Writes the program of a logic controller, from an example or a file, and checks it while the user types.
class PlcEditor : public QDialog {
    Q_OBJECT

public:
    /// Without a `program`, it starts with an empty one. `name` is the name of its file.
    PlcEditor(const QString& reference, std::vector<electronics::PlcTerminal> terminals, const std::string& program, QString name, QWidget* parent);

    [[nodiscard]] std::string Program() const;
    [[nodiscard]] QString Name() const { return name_; }

    /// Reads a program file into the editor. Says why when it can't.
    Q_INVOKABLE bool Open(const QString& file);
    Q_INVOKABLE bool Save(const QString& file);

public slots:
    /// Asks before it throws a changed program away.
    void reject() override;

private:
    [[nodiscard]] QWidget* MakeBar();
    [[nodiscard]] QWidget* MakeTerminals();
    void Start(int example);
    /// Whether the text may be replaced or lost.
    [[nodiscard]] bool MayLose(const QString& question);
    void Check();

    std::vector<electronics::PlcTerminal> terminals_;
    QString name_;
    CodeEditor* text_;
    QLabel* state_;
    QPushButton* toMistake_;
    QPushButton* use_ = nullptr;
    QTimer* wait_;
    int mistakeLine_ = 0;
};

} // namespace spark3d::ui::desktop
