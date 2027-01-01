#include "pdm_marks.hpp"

#include <QMouseEvent>
#include <QPainter>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace spark3d::ui::desktop {

using nlohmann::json;

namespace {

constexpr std::size_t kMostLines = 500;
constexpr qsizetype kMostPoints = 2000; // Of one line
constexpr double kStep = 0.002;         // Points closer than this look the same.

double Rounded(double value) { return std::round(value * 10000.0) / 10000.0; }

} // namespace

std::string ToText(const PdmMarks& marks) {
    json lines = json::array();
    for (const auto& line : marks.lines) {
        json points = json::array();
        for (const auto& point : line) {
            points.push_back(Rounded(point.x()));
            points.push_back(Rounded(point.y()));
        }
        lines.push_back(std::move(points));
    }
    return lines.empty() ? std::string() : json{{"page", marks.page}, {"lines", std::move(lines)}}.dump();
}

PdmMarks MarksFrom(const std::string& text) {
    PdmMarks marks;
    const json read = json::parse(text, nullptr, false);
    if (!read.is_object()) {
        return marks;
    }
    if (const auto page = read.find("page"); page != read.end() && page->is_number_integer() && *page >= 0 && *page < 1000) {
        marks.page = page->get<int>();
    }
    const auto lines = read.find("lines");
    if (lines == read.end() || !lines->is_array()) {
        return marks;
    }
    for (const auto& points : *lines) {
        QPolygonF line;
        if (!points.is_array() || marks.lines.size() == kMostLines || !std::ranges::all_of(points, [](const json& value) { return value.is_number(); })) {
            continue;
        }
        for (std::size_t i = 0; i + 1 < points.size() && line.size() < kMostPoints; i += 2) {
            line << QPointF(std::clamp(points[i].get<double>(), 0.0, 1.0), std::clamp(points[i + 1].get<double>(), 0.0, 1.0));
        }
        if (!line.isEmpty()) {
            marks.lines.push_back(std::move(line));
        }
    }
    return marks;
}

PdmMarkedPicture::PdmMarkedPicture(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("pdmMarkedPicture"));
    setMinimumSize(260, 240);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void PdmMarkedPicture::Show(const QImage& picture, const QString& text) {
    picture_ = picture;
    text_ = text;
    update();
}

void PdmMarkedPicture::SetMarks(PdmMarks marks) {
    marks_ = std::move(marks);
    isDown_ = false;
    update();
}

void PdmMarkedPicture::SetDrawing(bool on) {
    draws_ = on;
    setCursor(on ? Qt::CrossCursor : Qt::ArrowCursor);
}

void PdmMarkedPicture::TakeBack() {
    if (!marks_.lines.empty()) {
        marks_.lines.pop_back();
        update();
        emit Drawn();
    }
}

QRectF PdmMarkedPicture::Place() const {
    if (picture_.isNull()) {
        return {};
    }
    const QSizeF size = QSizeF(picture_.size()).scaled(QSizeF(this->size()) - QSizeF(12, 12), Qt::KeepAspectRatio);
    return {QPointF((width() - size.width()) / 2, (height() - size.height()) / 2), size};
}

void PdmMarkedPicture::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    painter.fillRect(rect(), Qt::white); // Drawings and marks have colors for a white page.
    painter.setPen(palette().color(QPalette::Mid));
    painter.drawRect(rect().adjusted(0, 0, -1, -1));
    if (picture_.isNull()) {
        painter.setPen(Qt::black);
        painter.drawText(rect().adjusted(12, 12, -12, -12), Qt::AlignCenter | Qt::TextWordWrap, text_);
        return;
    }
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    const QRectF place = Place();
    const QSize seen = (place.size() * devicePixelRatioF()).toSize();
    painter.drawImage(place, picture_.scaled(seen, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
    painter.setPen(QPen(QColor(214, 40, 40), 3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    for (const auto& line : marks_.lines) {
        QPolygonF shown;
        for (const auto& point : line) {
            shown << QPointF(place.x() + point.x() * place.width(), place.y() + point.y() * place.height());
        }
        shown.size() == 1 ? painter.drawPoint(shown.front()) : painter.drawPolyline(shown);
    }
}

void PdmMarkedPicture::Add(const QPointF& at) {
    const QRectF place = Place();
    const QPointF point(std::clamp((at.x() - place.x()) / place.width(), 0.0, 1.0), std::clamp((at.y() - place.y()) / place.height(), 0.0, 1.0));
    auto& line = marks_.lines.back();
    if (line.isEmpty() || ((point - line.back()).manhattanLength() >= kStep && line.size() < kMostPoints)) {
        line << point;
        update();
    }
}

void PdmMarkedPicture::mousePressEvent(QMouseEvent* event) {
    if (!draws_ || event->button() != Qt::LeftButton || !Place().contains(event->position()) || marks_.lines.size() == kMostLines) {
        QWidget::mousePressEvent(event);
        return;
    }
    isDown_ = true;
    marks_.lines.emplace_back();
    Add(event->position());
}

void PdmMarkedPicture::mouseMoveEvent(QMouseEvent* event) {
    if (isDown_) {
        Add(event->position());
    }
}

void PdmMarkedPicture::mouseReleaseEvent(QMouseEvent* event) {
    if (std::exchange(isDown_, false)) {
        Add(event->position());
        emit Drawn();
    }
}

} // namespace spark3d::ui::desktop
