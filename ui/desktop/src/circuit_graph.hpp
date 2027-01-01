#pragma once

#include <QColor>
#include <QString>
#include <QWidget>

#include <optional>
#include <vector>

namespace spark3d::ui::desktop {

/// Shows voltages over time, or other values with SetAxes. Pointing at the graph shows the values there.
class CircuitGraph : public QWidget {
    Q_OBJECT

public:
    struct Line {
        QString name;
        QColor color;
        const std::vector<double>* volts = nullptr; // As many as there are moments
    };

    /// What the graph shows. Without it, it shows volts over seconds from 0.
    struct Axes {
        QString across;     // Title of the horizontal axis, with its unit
        QString acrossUnit; // Behind a value of it
        QString up;
        QString upUnit;
        QString empty; // Shown while there is nothing to draw
        bool fromZero = true; // The vertical axis always includes 0
        int decimals = 1;     // Of the values at the pointer
    };

    explicit CircuitGraph(QWidget* parent = nullptr);

    void SetAxes(Axes axes);
    /// Draws a line at this place of the horizontal axis, for example the moment that is played.
    void SetMarker(std::optional<double> at);

    /// The caller keeps the numbers alive until the next call.
    void Show(const std::vector<double>* seconds, std::vector<Line> lines);

    /// The color of the line with this number, readable on light and dark backgrounds.
    [[nodiscard]] static QColor LineColor(int number);
    static constexpr int kColors = 8;

    [[nodiscard]] QSize sizeHint() const override { return {560, 360}; }

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    friend class GraphPainting; // Draws one curve after the other
    [[nodiscard]] QRectF PlotArea() const;

    const std::vector<double>* seconds_ = nullptr;
    std::vector<Line> lines_;
    std::optional<Axes> axes_;
    std::optional<double> marker_;
    std::optional<double> pointer_; // X of the mouse
};

} // namespace spark3d::ui::desktop
