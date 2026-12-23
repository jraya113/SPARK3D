#pragma once

#include "spark3d/sheetmetal/sheetmetal_types.hpp"

#include <QPainterPath>
#include <QTransform>
#include <QWidget>

namespace spark3d::ui::desktop {

/// A small drawing of the flat sheet, beside the part in the 3D view.
class FlatDrawing final : public QWidget {
    Q_OBJECT

public:
    FlatDrawing(const sheetmetal::FlatPattern& pattern, QWidget* parent);

    /// Shows one bend stronger. -1 shows none.
    void Highlight(int bend);
    [[nodiscard]] QSize sizeHint() const override;

signals:
    /// The user clicked on the line of a bend.
    void Picked(int bend);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

private:
    /// From the flat sheet in millimeters to the widget.
    [[nodiscard]] QTransform Fit() const;

    const sheetmetal::FlatPattern& pattern_;
    QPainterPath outline_;
    QPainterPath forms_;
    int highlighted_ = -1;
};

} // namespace spark3d::ui::desktop
