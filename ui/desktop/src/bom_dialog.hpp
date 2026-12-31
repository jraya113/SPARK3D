#pragma once

#include "spark3d/document/bom_settings.hpp"
#include "spark3d/document/length_unit.hpp"

#include <QDialog>
#include <QString>
#include <QStringList>

#include <functional>
#include <vector>

class QComboBox;
class QHBoxLayout;
class QLabel;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace spark3d::ui::desktop {

/// What the bill of materials needs from the window that shows it.
struct BomDialogHost {
    document::ICommandSession& session;
    std::function<std::vector<document::BomLine>()> lines;
    /// Shows whether a change worked.
    std::function<bool(const document::CommandResult&, const QString&)> report;
    std::function<void(const QString&)> refuse;
    std::function<void(const QString&)> tell;
    document::LengthUnit unit;
    QString documentName;
    QString folder; // Of the document. Empty until it is saved
};

/// The bill of materials of the document as a table that can be changed.
class BomDialog final : public QDialog {
    Q_OBJECT

public:
    BomDialog(BomDialogHost host, QWidget* parent);

private:
    void MakeTop();
    void MakeTable();
    void MakeButtons();
    QPushButton* MakeButton(QHBoxLayout& row, const QString& text, const char* name, const QString& tip);

    [[nodiscard]] QStringList Headings() const;
    [[nodiscard]] bool IsOwnColumn(int column) const;
    [[nodiscard]] QStringList CellsOf(const document::BomRow& row) const;
    [[nodiscard]] const document::BomRow& RowOf(const QTreeWidgetItem& entry) const;
    void Sort(std::vector<document::BomRow>& level) const;
    void Fill(QTreeWidgetItem* parent, const std::vector<document::BomRow>& level);
    [[nodiscard]] std::vector<document::BomRow> ReadRows();
    /// Makes the table anew.
    void Show();
    void ShowTotals();
    /// Changes the texts of the rows that are there. The rows stay, so that a click on the next cell is not lost.
    /// False when other rows are needed.
    bool Refresh();
    void Store(const document::BomSettings& changed);
    void SelectCell(const std::string& path, int column);

    void OnCellTyped(QTreeWidgetItem* entry, int column);
    void ChangeItemNumber(document::BomSettings& changed, const QTreeWidgetItem& entry, const std::string& text);
    void ChangeMass(document::BomSettings& changed, const document::BomLine& line, const std::string& text);
    void Renumber();
    void AddColumn();
    void RemoveColumn();
    void Export();

    BomDialogHost host_;
    QStringList usual_; // The headings of the columns that are always there
    document::BomSettings settings_;
    std::vector<document::BomRow> rows_;
    std::vector<const document::BomRow*> shown_; // By the number that an entry of the table carries
    std::vector<document::BomLine> lines_;

    QComboBox* view_ = nullptr;
    QPushButton* renumber_ = nullptr;
    QPushButton* removeColumn_ = nullptr;
    QTreeWidget* tree_ = nullptr;
    QLabel* total_ = nullptr;
};

} // namespace spark3d::ui::desktop
