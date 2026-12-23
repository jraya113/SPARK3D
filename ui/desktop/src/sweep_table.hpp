#pragma once

#include "parameter_dialog.hpp"
#include "spark3d/kernel/sweep_law.hpp"

#include <QObject>

#include <vector>

class QListWidget;
class QPushButton;

namespace spark3d::ui::desktop {

/// Rows in a command panel that say how large and how far turned a profile is along its path.
class SweepTable final : public QObject {
    Q_OBJECT

public:
    SweepTable(ParameterDialog& panel, std::vector<kernel::LawPoint> rows);

    void SetShown(bool on);
    [[nodiscard]] const std::vector<kernel::LawPoint>& Rows() const noexcept { return rows_; }

signals:
    void Changed();

private:
    void Refresh();
    void Take();
    void AddRow();
    void RemoveRow();

    ParameterDialog& panel_;
    std::vector<kernel::LawPoint> rows_; // In the order of their places
    std::size_t chosen_ = 0;
    bool filling_ = false; // The boxes follow the rows, and not the other way round
    QListWidget* list_ = nullptr;
    QPushButton* add_ = nullptr;
    QPushButton* remove_ = nullptr;
    ValueBox* at_ = nullptr;
    ValueBox* size_ = nullptr;
    ValueBox* twist_ = nullptr;
};

} // namespace spark3d::ui::desktop
