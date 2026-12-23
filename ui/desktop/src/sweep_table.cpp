#include "sweep_table.hpp"

#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <utility>

namespace spark3d::ui::desktop {

SweepTable::SweepTable(ParameterDialog& panel, std::vector<kernel::LawPoint> rows) : panel_(panel), rows_(std::move(rows)) {
    if (rows_.empty()) {
        rows_ = {{0.0, 1.0, 0.0}, {1.0, 1.0, 0.0}};
    }
    chosen_ = rows_.size() - 1;
    list_ = panel_.AddList(QStringLiteral("lawRows"), tr("Along the path:"), false);
    add_ = panel_.AddButton(QStringLiteral("addRow"), tr("Add Row"));
    remove_ = panel_.AddButton(QStringLiteral("removeRow"), tr("Remove Row"));
    at_ = panel_.AddNumber(QStringLiteral("rowAt"), tr("Place:"), QStringLiteral(" %"), 0.0, 0.0, 100.0);
    at_->setToolTip(tr("0 is where the path starts at the profile, and 100 is its end"));
    size_ = panel_.AddNumber(QStringLiteral("rowSize"), tr("Size:"), QStringLiteral(" %"), 100.0, 1.0, 10000.0);
    size_->setToolTip(tr("Compared with the sketch. The profile grows and shrinks around the path"));
    twist_ = panel_.AddAngle(QStringLiteral("rowTwist"), tr("Turned by:"), 0.0, -36000.0, 36000.0);

    connect(list_, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0 && !filling_) {
            chosen_ = static_cast<std::size_t>(row);
            Refresh();
        }
    });
    connect(add_, &QPushButton::clicked, this, &SweepTable::AddRow);
    connect(remove_, &QPushButton::clicked, this, &SweepTable::RemoveRow);
    for (auto* box : {at_, size_, twist_}) {
        connect(box, &QDoubleSpinBox::valueChanged, this, &SweepTable::Take);
    }
    Refresh();
}

void SweepTable::SetShown(bool on) {
    for (QWidget* input : std::initializer_list<QWidget*>{list_, add_, remove_, at_, size_, twist_}) {
        panel_.SetShown(input, on);
    }
}

void SweepTable::Refresh() {
    const bool before = std::exchange(filling_, true);
    list_->clear();
    for (const auto& row : rows_) {
        list_->addItem(tr("At %1 %: size %2 %, turned by %3°")
                           .arg(100.0 * row.at, 0, 'g', 5)
                           .arg(100.0 * row.scale, 0, 'g', 5)
                           .arg(row.twistDegrees, 0, 'g', 5));
    }
    list_->setCurrentRow(static_cast<int>(chosen_));
    const auto& row = rows_[chosen_];
    const auto show = [](ValueBox* box, double value) {
        if (std::abs(box->value() - value) > 5.0e-4) { // Not the box that is being typed into
            box->setValue(value);
        }
    };
    show(at_, 100.0 * row.at);
    show(size_, 100.0 * row.scale);
    show(twist_, row.twistDegrees);
    remove_->setEnabled(rows_.size() > 2);
    filling_ = before;
}

void SweepTable::Take() {
    if (filling_) {
        return;
    }
    const kernel::LawPoint row{at_->value() / 100.0, size_->value() / 100.0, twist_->value()};
    rows_[chosen_] = row;
    std::stable_sort(rows_.begin(), rows_.end(), [](const auto& a, const auto& b) { return a.at < b.at; });
    chosen_ = static_cast<std::size_t>(std::find(rows_.begin(), rows_.end(), row) - rows_.begin());
    Refresh();
    emit Changed();
}

void SweepTable::AddRow() {
    // Between the chosen row and the next one, with the values that are there already
    const std::size_t after = chosen_ + 1 < rows_.size() ? chosen_ + 1 : chosen_;
    const auto place = 0.5 * (rows_[after - 1].at + rows_[after].at);
    auto row = kernel::LawAt({rows_, false}, place);
    row.at = place;
    rows_.insert(rows_.begin() + static_cast<std::ptrdiff_t>(after), row);
    chosen_ = after;
    Refresh();
    emit Changed();
}

void SweepTable::RemoveRow() {
    if (rows_.size() < 3) {
        return;
    }
    rows_.erase(rows_.begin() + static_cast<std::ptrdiff_t>(chosen_));
    chosen_ = std::min(chosen_, rows_.size() - 1);
    Refresh();
    emit Changed();
}

} // namespace spark3d::ui::desktop
