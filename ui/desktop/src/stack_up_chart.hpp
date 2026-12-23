#pragma once

#include "spark3d/document/length_unit.hpp"
#include "spark3d/mbd/stack_up.hpp"

#include <QWidget>

#include <optional>

namespace spark3d::ui::desktop {

/// How often each value of a stack-up comes up, with the worst case and what it must keep to.
class StackUpChart : public QWidget {
public:
    explicit StackUpChart(QWidget* parent = nullptr);

    void Show(mbd::StackResult result, std::optional<double> lowest, std::optional<double> highest, document::LengthUnit unit);

    [[nodiscard]] QSize sizeHint() const override { return {300, 150}; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    mbd::StackResult result_;
    document::LengthUnit unit_ = document::LengthUnit::Millimeter;
    std::optional<double> lowest_;
    std::optional<double> highest_;
};

} // namespace spark3d::ui::desktop
