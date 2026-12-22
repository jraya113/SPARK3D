#include "circuit_screen.hpp"

#include <QFontDatabase>
#include <QImage>
#include <QPainter>
#include <QPolygonF>

#include <algorithm>
#include <array>
#include <iterator>

namespace spark3d::ui::desktop {

CircuitScreen::CircuitScreen(QWidget* parent) : QWidget(parent) {
    setMinimumSize(260, 120);
}

void CircuitScreen::Show(const electronics::Screen* screen) {
    screen_ = screen;
    Describe();
    update();
}

void CircuitScreen::SetTime(double seconds) {
    seconds_ = seconds;
    Describe();
    update();
}

const electronics::Screen::Frame* CircuitScreen::Frame() const {
    if (!screen_ || screen_->frames.empty()) {
        return nullptr;
    }
    const auto next = std::ranges::upper_bound(screen_->frames, seconds_, {}, &electronics::Screen::Frame::seconds);
    return next == screen_->frames.begin() ? &*next : &*std::prev(next);
}

void CircuitScreen::Describe() {
    const auto* frame = Frame();
    QString text;
    if (frame && screen_->kind == electronics::Screen::Kind::Text) {
        text = QString::fromStdString(frame->content);
    } else if (frame && screen_->kind == electronics::Screen::Kind::Digits) {
        text = QString::fromStdString(electronics::DigitText(frame->content));
    } else if (frame) {
        text = tr("A picture of %1 × %2 dots").arg(screen_->columns).arg(screen_->rows);
    }
    setAccessibleDescription(text); // For people who can't see it
}

QRectF CircuitScreen::Area(double width, double height) const {
    const double scale = std::min((this->width() - 24.0) / width, (this->height() - 24.0) / height);
    const QSizeF size(width * scale, height * scale);
    return {QPointF((this->width() - size.width()) / 2.0, (this->height() - size.height()) / 2.0), size};
}

void CircuitScreen::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const auto* frame = Frame();
    if (!frame) {
        return;
    }
    switch (screen_->kind) {
        case electronics::Screen::Kind::Text: DrawText(painter, frame->content); break;
        case electronics::Screen::Kind::Pixels: DrawPixels(painter, frame->content); break;
        case electronics::Screen::Kind::Digits: DrawDigits(painter, frame->content); break;
    }
}

void CircuitScreen::DrawText(QPainter& painter, const std::string& content) const {
    const auto lines = QString::fromStdString(content).split(QLatin1Char('\n'));
    const QRectF area = Area(screen_->columns * 6.0 + 4.0, screen_->rows * 9.5 + 4.0);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0x9c, 0xb8, 0x2c));
    painter.drawRoundedRect(area, 6, 6);
    const double unit = area.width() / (screen_->columns * 6.0 + 4.0);
    QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    font.setPixelSize(std::max(4, static_cast<int>(unit * 7.6)));
    painter.setFont(font);
    for (int row = 0; row < screen_->rows && row < lines.size(); ++row) {
        for (int column = 0; column < screen_->columns; ++column) {
            const QRectF cell(area.left() + unit * (2.0 + column * 6.0), area.top() + unit * (2.5 + row * 9.5), unit * 5.4, unit * 8.5);
            painter.fillRect(cell, QColor(0x92, 0xad, 0x28)); // Each character has a field of its own.
            if (column < lines[row].size()) {
                painter.setPen(QColor(0x1c, 0x26, 0x10));
                painter.drawText(cell, Qt::AlignCenter, lines[row].mid(column, 1));
            }
        }
    }
}

void CircuitScreen::DrawPixels(QPainter& painter, const std::string& content) const {
    if (content.size() != static_cast<std::size_t>(screen_->columns) * static_cast<std::size_t>(screen_->rows)) {
        return;
    }
    QImage image(screen_->columns, screen_->rows, QImage::Format_RGB32);
    for (int y = 0; y < screen_->rows; ++y) {
        for (int x = 0; x < screen_->columns; ++x) {
            const bool isLit = content[static_cast<std::size_t>(y) * static_cast<std::size_t>(screen_->columns) + static_cast<std::size_t>(x)] == '1';
            image.setPixel(x, y, isLit ? qRgb(0xd8, 0xf2, 0xff) : qRgb(0x08, 0x0a, 0x0e));
        }
    }
    const QRectF area = Area(screen_->columns + 6.0, screen_->rows + 6.0);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0x08, 0x0a, 0x0e));
    painter.drawRoundedRect(area, 6, 6);
    const double unit = area.width() / (screen_->columns + 6.0);
    painter.drawImage(area.adjusted(3 * unit, 3 * unit, -3 * unit, -3 * unit), image);
}

void CircuitScreen::DrawDigits(QPainter& painter, const std::string& content) const {
    const QRectF area = Area(screen_->columns * 14.0 + 2.0, 22.0);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0x1a, 0x10, 0x10));
    painter.drawRoundedRect(area, 6, 6);
    const double unit = area.width() / (screen_->columns * 14.0 + 2.0);
    const QString text = QString::fromStdString(content);
    // Both ends of the segments A to G in a digit that is 7 wide and 14 high
    static constexpr std::array<std::array<double, 4>, 7> kSegments{{{0, 0, 7, 0}, {7, 0, 7, 7}, {7, 7, 7, 14}, {0, 14, 7, 14}, {0, 7, 0, 14}, {0, 0, 0, 7}, {0, 7, 7, 7}}};
    for (int digit = 0; digit < screen_->columns; ++digit) {
        const uint lit = text.mid(digit * 2, 2).toUInt(nullptr, 16);
        // Leaning to the right, as on most displays
        const auto place = [&](double x, double y) {
            return QPointF(area.left() + unit * (3.0 + digit * 14.0 + x + (14.0 - y) * 0.09), area.top() + unit * (4.0 + y));
        };
        const auto color = [lit](int segment) { return lit >> segment & 1U ? QColor(0xff, 0x3a, 0x2a) : QColor(0x38, 0x1c, 0x1a); };
        for (int segment = 0; segment < 7; ++segment) {
            const auto& [x1, y1, x2, y2] = kSegments[static_cast<std::size_t>(segment)];
            const double dx = x2 > x1 ? 1.0 : 0.0;
            const double dy = y2 > y1 ? 1.0 : 0.0;
            constexpr double kGap = 0.25;
            constexpr double kHalf = 0.8;
            QPolygonF shape;
            shape << place(x1 + dx * kGap, y1 + dy * kGap) << place(x1 + dx * (kGap + kHalf) + dy * kHalf, y1 + dy * (kGap + kHalf) - dx * kHalf)
                  << place(x2 - dx * (kGap + kHalf) + dy * kHalf, y2 - dy * (kGap + kHalf) - dx * kHalf) << place(x2 - dx * kGap, y2 - dy * kGap)
                  << place(x2 - dx * (kGap + kHalf) - dy * kHalf, y2 - dy * (kGap + kHalf) + dx * kHalf)
                  << place(x1 + dx * (kGap + kHalf) - dy * kHalf, y1 + dy * (kGap + kHalf) + dx * kHalf);
            painter.setBrush(color(segment));
            painter.drawPolygon(shape);
        }
        painter.setBrush(color(7));
        painter.drawEllipse(place(9.2, 14.0), unit * 0.9, unit * 0.9);
    }
}

} // namespace spark3d::ui::desktop
