#pragma once

#include "spark3d/document/length_unit.hpp"
#include "spark3d/machining/machine.hpp"

#include <QDialog>

#include <functional>
#include <vector>

class QLabel;
class QTableWidget;

namespace spark3d::ui::desktop {

/// The end mills of a milling setup. The computer remembers a list of its own, from which a setup can take tools.
class ToolTableDialog final : public QDialog {
    Q_OBJECT

public:
    ToolTableDialog(std::vector<machining::Tool> tools, document::LengthUnit unit, QWidget* parent);

    [[nodiscard]] std::vector<machining::Tool> Tools() const;

    /// The tools that this computer remembers.
    [[nodiscard]] static std::vector<machining::Tool> Remembered();

private:
    void AddRow(const machining::Tool& tool);
    void Add();
    void Remove();
    /// Lets the user pick one of the remembered tools.
    void TakeRemembered();
    void Remember();
    void Accept();
    /// Why these tools cannot be used, or nothing.
    [[nodiscard]] QString Problem() const;
    [[nodiscard]] int FreeNumber() const;

    document::LengthUnit unit_;
    QTableWidget* table_ = nullptr;
    QLabel* message_ = nullptr;
};

} // namespace spark3d::ui::desktop
