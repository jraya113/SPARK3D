#include "circuit_graph.hpp"

#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPolygonF>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

/// A round distance between grid lines that gives about `count` of them.
double RoundStep(double range, int count) {
    const double rough = range / count;
    const double power = std::pow(10.0, std::floor(std::log10(rough)));
    const double digit = rough / power;
    return power * (digit < 1.5 ? 1.0 : digit < 3.5 ? 2.0 : digit < 7.5 ? 5.0 : 10.0);
}

struct TimeUnit {
    double factor;
    QString name;
};

TimeUnit UnitFor(double seconds) {
    if (seconds < 1e-3) {
        return {1e6, QStringLiteral("µs")};
    }
    return seconds < 1.0 ? TimeUnit{1e3, QStringLiteral("ms")} : TimeUnit{1.0, QStringLiteral("s")};
}

} // namespace

CircuitGraph::CircuitGraph(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setMinimumSize(320, 200);
}

QColor CircuitGraph::LineColor(int number) {
    static constexpr std::array<QRgb, kColors> kPalette{0xff2f7ed8, 0xffd9480f, 0xff2b9348, 0xffb5179e, 0xffc99700, 0xff0f9aa8, 0xff8559d6, 0xffa0522d};
    return QColor(kPalette[static_cast<std::size_t>(number % kColors)]);
}

void CircuitGraph::Show(const std::vector<double>* seconds, std::vector<Line> lines) {
    seconds_ = seconds;
    lines_ = std::move(lines);
    update();
}

void CircuitGraph::SetAxes(Axes axes) {
    axes_ = std::move(axes);
    update();
}

void CircuitGraph::SetMarker(std::optional<double> at) {
    marker_ = at;
    update();
}

QRectF CircuitGraph::PlotArea() const {
    const auto text = fontMetrics();
    return QRectF(rect()).adjusted(text.horizontalAdvance(QStringLiteral("-000.00 ")) + 6, text.height(), -text.height(), -2.2 * text.height());
}

/// Draws one curve after the other
class GraphPainting {
public:
    explicit GraphPainting(CircuitGraph& graph) : graph_(graph) {}

    void Run();

private:
    double X(double seconds);
    double Y(double volts);
    static int Decimals(double step);
    /// Lines and numbers of the axes
    void PaintGrid();
    /// The values at the pointer
    void PaintPointer();

    CircuitGraph& graph_;
    QPainter painter_{&graph_};
    QRectF area_;
    double low_ = 0.0;
    double high_ = 0.0;
    double start_ = 0.0;
    double end_ = 0.0;
    QLocale locale_;
    TimeUnit unit_;
    QColor grid_;
    int textHeight_ = 0;
};

void GraphPainting::Run() {
    painter_.fillRect(graph_.rect(), graph_.palette().base());
    area_ = graph_.PlotArea();
    painter_.setPen(graph_.palette().color(QPalette::Text));
    if (!graph_.seconds_ || graph_.seconds_->size() < 2 || graph_.lines_.empty()) {
        if (graph_.axes_) {
            painter_.drawText(graph_.rect(), Qt::AlignCenter, graph_.axes_->empty);
            return;
        }
        painter_.drawText(graph_.rect(), Qt::AlignCenter,
                          graph_.seconds_ ? CircuitGraph::tr("Check a connection to see its voltage.")
                                          : CircuitGraph::tr("Click Simulate to see the voltages."));
        return;
    }

    const bool fromZero = !graph_.axes_ || graph_.axes_->fromZero;
    low_ = fromZero ? 0.0 : graph_.lines_.front().volts->front();
    high_ = low_;
    for (const auto& line : graph_.lines_) {
        const auto [least, most] = std::ranges::minmax(*line.volts);
        low_ = std::min(low_, least);
        high_ = std::max(high_, most);
    }
    if (high_ - low_ < 1e-9) {
        high_ = low_ + 1.0;
    }
    const double margin = 0.05 * (high_ - low_);
    high_ += margin;
    low_ -= low_ < 0.0 || !fromZero ? margin : 0.0;
    start_ = graph_.axes_ ? graph_.seconds_->front() : 0.0;
    end_ = graph_.seconds_->back();

    unit_ = graph_.axes_ ? TimeUnit{1.0, graph_.axes_->acrossUnit} : UnitFor(end_);
    grid_ = graph_.palette().color(QPalette::Text);
    grid_.setAlphaF(0.18F);
    textHeight_ = graph_.fontMetrics().height();
    PaintGrid();

    painter_.setRenderHint(QPainter::Antialiasing);
    painter_.save();
    painter_.setClipRect(area_.adjusted(-1, -1, 1, 1));
    for (const auto& line : graph_.lines_) {
        QPolygonF points;
        for (std::size_t i = 0; i < graph_.seconds_->size(); ++i) {
            points << QPointF(X((*graph_.seconds_)[i]), Y((*line.volts)[i]));
        }
        painter_.setPen(QPen(line.color, 1.8));
        painter_.drawPolyline(points);
    }
    painter_.restore();
    if (graph_.marker_ && *graph_.marker_ >= start_ && *graph_.marker_ <= end_) {
        painter_.setPen(QPen(graph_.palette().color(QPalette::Highlight), 1.5));
        painter_.drawLine(QPointF(X(*graph_.marker_), area_.top()), QPointF(X(*graph_.marker_), area_.bottom()));
    }

    PaintPointer();
}

double GraphPainting::X(double seconds) {
    return area_.left() + area_.width() * (seconds - start_) / (end_ - start_);
}

double GraphPainting::Y(double volts) {
    return area_.bottom() - area_.height() * (volts - low_) / (high_ - low_);
}

int GraphPainting::Decimals(double step) {
    return std::max(0, static_cast<int>(-std::floor(std::log10(step) + 1e-9)));
}

void GraphPainting::PaintGrid() {
    const double voltStep = RoundStep(high_ - low_, 6);
    for (double v = std::ceil(low_ / voltStep) * voltStep; v <= high_; v += voltStep) {
        painter_.setPen(grid_);
        painter_.drawLine(QPointF(area_.left(), Y(v)), QPointF(area_.right(), Y(v)));
        painter_.setPen(graph_.palette().color(QPalette::Text));
        painter_.drawText(QRectF(0, Y(v) - textHeight_, area_.left() - 6, 2 * textHeight_), Qt::AlignRight | Qt::AlignVCenter,
                          locale_.toString(std::abs(v) < voltStep / 1e3 ? 0.0 : v, 'f', Decimals(voltStep)));
    }
    const double timeStep = RoundStep((end_ - start_) * unit_.factor, 6);
    for (double t = std::ceil(start_ * unit_.factor / timeStep - 1.0e-9) * timeStep; t <= end_ * unit_.factor * 1.0001; t += timeStep) {
        const double at = X(t / unit_.factor);
        painter_.setPen(grid_);
        painter_.drawLine(QPointF(at, area_.top()), QPointF(at, area_.bottom()));
        painter_.setPen(graph_.palette().color(QPalette::Text));
        painter_.drawText(QRectF(at - 60, area_.bottom() + 2, 120, textHeight_), Qt::AlignHCenter, locale_.toString(t, 'f', Decimals(timeStep)));
    }
    painter_.drawText(QRectF(area_.left(), area_.bottom() + 2 + textHeight_, area_.width(), textHeight_), Qt::AlignHCenter,
                      graph_.axes_ ? graph_.axes_->across : CircuitGraph::tr("Time in %1").arg(unit_.name));
    painter_.drawText(QRectF(4, 0, area_.width(), textHeight_), Qt::AlignLeft, graph_.axes_ ? graph_.axes_->up : CircuitGraph::tr("Volts"));
    if (graph_.axes_ && graph_.lines_.size() > 1) {
        double right = area_.right();
        for (auto line = graph_.lines_.rbegin(); line != graph_.lines_.rend(); ++line) {
            const int width = graph_.fontMetrics().horizontalAdvance(line->name);
            painter_.setPen(line->color);
            painter_.drawText(QRectF(right - width, 0, width + 1, textHeight_), Qt::AlignLeft, line->name);
            right -= width + 16;
        }
    }
}

void GraphPainting::PaintPointer() {
    if (!graph_.pointer_ || *graph_.pointer_ < area_.left() || *graph_.pointer_ > area_.right()) {
        return;
    }
    const double at = start_ + (*graph_.pointer_ - area_.left()) / area_.width() * (end_ - start_);
    const auto next = std::ranges::lower_bound(*graph_.seconds_, at);
    const auto index = static_cast<std::size_t>(std::min(next - graph_.seconds_->begin(), static_cast<std::ptrdiff_t>(graph_.seconds_->size()) - 1));
    painter_.setPen(graph_.palette().color(QPalette::Text));
    painter_.drawLine(QPointF(*graph_.pointer_, area_.top()), QPointF(*graph_.pointer_, area_.bottom()));
    QStringList texts{locale_.toString(at * unit_.factor, 'g', 4) + QLatin1Char(' ') + unit_.name};
    int width = graph_.fontMetrics().horizontalAdvance(texts.front());
    for (const auto& line : graph_.lines_) {
        texts << line.name + QStringLiteral(": ") +
                     locale_.toString((*line.volts)[index], 'f', graph_.axes_ ? graph_.axes_->decimals : 3) + QLatin1Char(' ') +
                     (graph_.axes_ ? graph_.axes_->upUnit : QStringLiteral("V"));
        width = std::max(width, graph_.fontMetrics().horizontalAdvance(texts.back()));
    }
    QRectF box(*graph_.pointer_ + 10, area_.top() + 6, width + 16, textHeight_ * static_cast<double>(texts.size()) + 10);
    if (box.right() > area_.right()) {
        box.moveRight(*graph_.pointer_ - 10);
    }
    painter_.setBrush(graph_.palette().color(QPalette::ToolTipBase));
    painter_.drawRect(box);
    for (int i = 0; i < texts.size(); ++i) {
        painter_.setPen(i == 0 ? graph_.palette().color(QPalette::ToolTipText) : graph_.lines_[static_cast<std::size_t>(i - 1)].color);
        painter_.drawText(QPointF(box.left() + 8, box.top() + 5 + graph_.fontMetrics().ascent() + i * textHeight_), texts[i]);
    }
}

void CircuitGraph::paintEvent(QPaintEvent*) {
    GraphPainting(*this).Run();
}

void CircuitGraph::mouseMoveEvent(QMouseEvent* event) {
    pointer_ = event->position().x();
    update();
}

void CircuitGraph::leaveEvent(QEvent*) {
    pointer_.reset();
    update();
}

} // namespace spark3d::ui::desktop
