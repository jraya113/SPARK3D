#pragma once

#include "spark3d/document/bar_cuts.hpp"
#include "spark3d/document/length_unit.hpp"

#include <QDialog>

#include <vector>

class QLabel;
class QTableWidget;

namespace spark3d::ui::desktop {

class ValueBox;

/// How to saw the members of a cut list from the bars that one can buy: how many bars, and which
/// pieces come from each. The lengths of the bars and the width of the blade are remembered.
class StockBarsDialog final : public QDialog {
    Q_OBJECT

public:
    StockBarsDialog(std::vector<document::CutListRow> rows, document::LengthUnit unit, QWidget* parent);

signals:
    /// The table was written to a file.
    void Saved();

private:
    ValueBox* AddLength(const QString& name, double value, double least, double most);
    void FillSections();
    /// Works out the bars again after a change.
    void Refresh();
    /// Takes the lengths from the fields and remembers them.
    void ReadStock();
    void ShowNumbers();
    void ShowBars();
    void Save();
    [[nodiscard]] QString Shown(double mm) const;

    std::vector<document::CutListRow> rows_;
    std::vector<generators::BarPiece> pieces_;
    std::vector<std::string> sections_;
    generators::BarStock stock_;
    generators::BarPlan plan_;
    document::LengthUnit unit_;
    ValueBox* length_ = nullptr;
    ValueBox* blade_ = nullptr;
    ValueBox* trim_ = nullptr;
    QTableWidget* buy_ = nullptr;
    QTableWidget* bars_ = nullptr;
    QLabel* note_ = nullptr;
};

} // namespace spark3d::ui::desktop
