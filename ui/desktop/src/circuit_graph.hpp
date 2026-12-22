#pragma once

#include <QColor>
#include <QString>
#include <QWidget>

#include <optional>
#include <vector>

namespace spark3d::ui::desktop {

/// Shows voltages over time. Pointing at the graph shows the values at that moment.
class CircuitGraph : public QWidget {
    Q_OBJECT

public:
    struct Line {
        QString name;
        QColor color;
        const std::vector<double>* volts = nullptr; // As many as there are moments
    };

    explicit CircuitGraph(QWidget* parent = nullptr);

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
    [[nodiscard]] QRectF PlotArea() const;

    const std::vector<double>* seconds_ = nullptr;
    std::vector<Line> lines_;
    std::optional<double> pointer_; // X of the mouse
};

} // namespace spark3d::ui::desktop
