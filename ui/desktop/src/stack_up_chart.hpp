#pragma once

#include "spark3d/mbd/stack_up.hpp"

#include <QString>
#include <QWidget>

#include <optional>

namespace spark3d::ui::desktop {

/// How values are written
struct ValueFormat {
    double scale = 1.0; // Of the unit, in millimeters or degrees
    int decimals = 3;
    QString symbol; // With the space before it, when the unit has one
};

/// How often each value of a stack-up comes up, with the worst case and what it must keep to.
class StackUpChart : public QWidget {
public:
    explicit StackUpChart(QWidget* parent = nullptr);

    void Show(mbd::StackResult result, std::optional<double> lowest, std::optional<double> highest, ValueFormat format);

    [[nodiscard]] QSize sizeHint() const override { return {300, 150}; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    mbd::StackResult result_;
    ValueFormat format_;
    std::optional<double> lowest_;
    std::optional<double> highest_;
};

} // namespace spark3d::ui::desktop
