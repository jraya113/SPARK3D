#pragma once

#include "spark3d/document/length_unit.hpp"
#include "spark3d/sheetmetal/sheetmetal_types.hpp"

#include <QDialog>
#include <QWidget>

#include <functional>

namespace spark3d::ui::desktop {

/// Draws an unfolded sheet with its bend lines.
class FlatPatternView final : public QWidget {
public:
    FlatPatternView(sheetmetal::FlatPattern pattern, QWidget* parent);

    /// Shows one bend in the accent color. -1 shows none.
    void Highlight(int bend);
    [[nodiscard]] QSize sizeHint() const override { return {720, 420}; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    sheetmetal::FlatPattern pattern_;
    int highlighted_ = -1;
};

/// The flat pattern of a part, with its size and a table of its bends.
class FlatPatternWindow final : public QDialog {
public:
    FlatPatternWindow(const sheetmetal::FlatPattern& pattern, document::LengthUnit unit,
                      const std::function<void()>& exportDxf, QWidget* parent);
};

} // namespace spark3d::ui::desktop
