#pragma once

#include "spark3d/electronics/circuit.hpp"

#include <QWidget>

namespace spark3d::ui::desktop {

/// Draws a display of a simulated circuit as it looked at one moment.
class CircuitScreen : public QWidget {
    Q_OBJECT

public:
    explicit CircuitScreen(QWidget* parent = nullptr);

    /// The caller keeps the display alive until the next call. Null shows nothing.
    void Show(const electronics::Screen* screen);
    void SetTime(double seconds);

    [[nodiscard]] QSize sizeHint() const override { return {520, 260}; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    /// What the display showed at the time, or nothing.
    [[nodiscard]] const electronics::Screen::Frame* Frame() const;
    void Describe();
    void DrawText(QPainter& painter, const std::string& content) const;
    void DrawPixels(QPainter& painter, const std::string& content) const;
    void DrawDigits(QPainter& painter, const std::string& content) const;
    /// The largest area in the middle with these proportions.
    [[nodiscard]] QRectF Area(double width, double height) const;

    const electronics::Screen* screen_ = nullptr;
    double seconds_ = 0.0;
};

} // namespace spark3d::ui::desktop
