// The planes, axes and points of the model in the open sketch, for the Project tool.
#include "sketch_canvas.hpp"

#include "sketch_canvas_parts.hpp"
#include "theme.hpp"

#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>
#include <utility>

namespace spark3d::ui::desktop {

using namespace detail;
using Trace = sketch::ProjectedDatum::Trace;

namespace {

bool HaveSameTrace(const sketch::ProjectedDatum& a, const sketch::ProjectedDatum& b) {
    constexpr double kSame = 1.0e-6;
    return a.trace == b.trace && Distance(a.at, b.at) < kSame && Distance(a.way, b.way) < kSame;
}

} // namespace

void SketchCanvas::SetDatums(std::vector<sketch::ProjectedDatum> datums) {
    datums_ = std::move(datums);
    hover_ = {};
    update();
}

bool SketchCanvas::IsOffered(const sketch::ProjectedDatum& datum) {
    // The sketch draws its own axes. The planes of the origin are hidden in most models, but wanted here.
    return datum.trace != Trace::None && !datum.isOwn && (datum.shown || datum.id.starts_with("origin/"));
}

std::vector<Vec2> SketchCanvas::TraceOf(const sketch::ProjectedDatum& datum) const {
    if (datum.trace == Trace::Point) {
        return {datum.at};
    }
    const double reach = AxisReach();
    return {{datum.at.u - reach * datum.way.u, datum.at.v - reach * datum.way.v},
            {datum.at.u + reach * datum.way.u, datum.at.v + reach * datum.way.v}};
}

std::optional<std::size_t> SketchCanvas::DatumAt(const QPointF& screen) const {
    std::optional<std::size_t> nearest;
    for (const auto trace : {Trace::Point, Trace::Line}) { // Points first, because lines often run through them
        double reach = reach_ * kPointReach;
        for (std::size_t i = 0; i < datums_.size() && ToSketch(screen); ++i) {
            if (datums_[i].trace != trace || !IsOffered(datums_[i])) {
                continue;
            }
            // At the same place, a point comes before an upright axis.
            const double distance = trace == Trace::Line                            ? PixelsTo(TraceOf(datums_[i]), screen)
                                    : datums_[i].kind == document::DatumKind::Point ? Distance(ToScreen(datums_[i].at), screen)
                                                                                    : Distance(ToScreen(datums_[i].at), screen) + 0.5;
            if (distance < reach) {
                reach = distance;
                nearest = i;
            }
        }
        if (nearest) {
            break;
        }
    }
    return nearest;
}

bool SketchCanvas::TakeDatum(const std::string& id) {
    if (tool_ != Tool::Project) {
        return false;
    }
    const auto found = std::find_if(datums_.begin(), datums_.end(), [&](const auto& d) { return d.id == id; });
    if (found == datums_.end()) {
        emit Message(tr("This cannot be projected, because it comes after the sketch or belongs to another part."));
        return true;
    }
    ProjectDatum(*found);
    return true;
}

void SketchCanvas::ProjectDatum(const sketch::ProjectedDatum& datum) {
    if (!Done(editor_.Project(datum))) {
        return;
    }
    const QString name = QString::fromStdString(datum.name);
    emit Message(datum.trace == Trace::Point ? tr("Projected %1 as a point. It can carry constraints and dimensions now.").arg(name)
                                             : tr("Projected %1 as a line. It can carry constraints and dimensions now.").arg(name));
}

void SketchCanvas::DrawDatums(QPainter& painter) const {
    const QColor color = CurrentTheme().dark ? QColor(0xe0, 0xb0, 0x50) : QColor(0xa1, 0x62, 0x07);
    painter.save();
    painter.setBrush(Qt::NoBrush);
    for (const auto& datum : datums_) {
        if (!IsOffered(datum)) {
            continue;
        }
        painter.setPen(QPen(color, 1.2, datum.trace == Trace::Line ? Qt::DashDotLine : Qt::SolidLine));
        if (datum.trace == Trace::Line) {
            painter.drawPath(PathThrough(TraceOf(datum)));
        } else {
            painter.drawEllipse(ToScreen(datum.at), 4.5, 4.5);
        }
    }
    painter.restore();
}

void SketchCanvas::DrawDatumHover(QPainter& painter, std::size_t index) const {
    if (index >= datums_.size()) {
        return;
    }
    const auto& datum = datums_[index];
    if (datum.trace == Trace::Line) {
        painter.drawPath(PathThrough(TraceOf(datum)));
    } else {
        painter.drawEllipse(ToScreen(datum.at), 4.5, 4.5);
    }
    QStringList names; // A plane and an axis in it are often the same line.
    for (const auto& each : datums_) {
        if (IsOffered(each) && HaveSameTrace(each, datum)) {
            names << QString::fromStdString(each.name);
        }
    }
    DrawName(painter, cursor_, names.join(QStringLiteral(", ")));
}

} // namespace spark3d::ui::desktop
