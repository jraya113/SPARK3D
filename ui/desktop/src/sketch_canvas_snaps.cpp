// Where a click lands in the open sketch, and what shows before it: the mark of a snap and the
// highlight of what the click would take.
#include "sketch_canvas.hpp"

#include "theme.hpp"

#include <QPainter>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <optional>

namespace spark3d::ui::desktop {

namespace {

using kernel::ProfileCurve;
using kernel::SketchCurveKind;
using kernel::Vec2;

constexpr double kPointReach = 9.0; // Pixels

double Distance(const Vec2& a, const Vec2& b) {
    return std::hypot(a.u - b.u, a.v - b.v);
}
double Distance(const QPointF& a, const QPointF& b) {
    return std::hypot(a.x() - b.x(), a.y() - b.y());
}
Vec2 Middle(const Vec2& a, const Vec2& b) {
    return {0.5 * (a.u + b.u), 0.5 * (a.v + b.v)};
}

bool IsRound(const ProfileCurve& curve) {
    return curve.kind == SketchCurveKind::Circle || curve.kind == SketchCurveKind::Arc;
}

double RadiusOf(const ProfileCurve& curve) {
    return curve.kind == SketchCurveKind::Circle ? curve.radius : Distance(curve.points[0], curve.points[1]);
}

/// Whether a place on the full circle of an arc is on the arc, which runs counter-clockwise.
bool IsWithin(const ProfileCurve& curve, const Vec2& at) {
    if (curve.kind == SketchCurveKind::Circle) {
        return true;
    }
    const auto angle = [&](const Vec2& p) { return std::atan2(p.v - curve.points[0].v, p.u - curve.points[0].u); };
    const auto turn = [](double a) { return a < 0.0 ? a + 2.0 * std::numbers::pi : a; };
    const double start = angle(curve.points[1]);
    return turn(angle(at) - start) <= turn(angle(curve.points[2]) - start);
}

/// Where the pieces from a to b and from c to d cross.
std::optional<Vec2> Crossing(const Vec2& a, const Vec2& b, const Vec2& c, const Vec2& d) {
    const Vec2 p{b.u - a.u, b.v - a.v};
    const Vec2 q{d.u - c.u, d.v - c.v};
    const double across = p.u * q.v - p.v * q.u;
    if (std::abs(across) < 1.0e-9 * std::max(std::hypot(p.u, p.v) * std::hypot(q.u, q.v), 1.0e-12)) {
        return std::nullopt;
    }
    const Vec2 gap{c.u - a.u, c.v - a.v};
    const double t = (gap.u * q.v - gap.v * q.u) / across;
    const double s = (gap.u * p.v - gap.v * p.u) / across;
    return t >= 0.0 && t <= 1.0 && s >= 0.0 && s <= 1.0 ? std::optional(Vec2{a.u + t * p.u, a.v + t * p.v}) : std::nullopt;
}

/// The nearest place on a curve, exact for lines and round ones.
Vec2 PlaceOn(const ProfileCurve& curve, const Vec2& at) {
    if (IsRound(curve)) {
        const Vec2& center = curve.points[0];
        const double away = std::max(Distance(at, center), 1.0e-12);
        const double factor = RadiusOf(curve) / away;
        return {center.u + factor * (at.u - center.u), center.v + factor * (at.v - center.v)};
    }
    if (curve.kind == SketchCurveKind::Line) {
        const Vec2& a = curve.points[0];
        const double du = curve.points[1].u - a.u;
        const double dv = curve.points[1].v - a.v;
        const double t = ((at.u - a.u) * du + (at.v - a.v) * dv) / std::max(du * du + dv * dv, 1.0e-12);
        return {a.u + t * du, a.v + t * dv};
    }
    return at;
}

} // namespace

void SketchCanvas::SetSnaps(const SketchSnaps& snaps) {
    snaps_ = snaps;
    update();
}

/// Finds the place that the cursor snaps to
class SnapSearch {
public:
    SnapSearch(const SketchCanvas& canvas, const QPointF& screen) : canvas_(canvas), screen_(screen) {}

    SketchCanvas::Snap Run();

private:
    bool Offer(const Vec2& at, const SketchCanvas::Snap& snap);
    void OfferCurves();
    void OfferCrossings();
    const sketch::ProjectedEdge2D* OfferModel();

    const SketchCanvas& canvas_;
    const QPointF& screen_;
    const document::SketchData* drawn_ = nullptr;
    double limit_ = 0.0;
    SketchCanvas::Snap best_;
    double reach_ = 0.0;
    std::vector<std::pair<int, ProfileCurve>> nearby_;
};

SketchCanvas::Snap SnapSearch::Run() {
    SketchCanvas::Snap free;
    free.at = canvas_.ToSketch(screen_).value_or(Vec2{});
    if (!canvas_.snaps_.on || canvas_.snapsPaused_) {
        return free;
    }
    drawn_ = &canvas_.editor_.Data();
    limit_ = canvas_.reach_ * kPointReach;
    reach_ = limit_;

    // What the sketch has comes before the model, because it needs no projection.
    const auto hidden = document::HiddenPointsOf(*drawn_);
    for (const auto& point : drawn_->points) {
        const bool isWanted = canvas_.IsCenter(point.id) ? canvas_.snaps_.centers : canvas_.snaps_.ends;
        if (isWanted && !canvas_.IsAxisEnd(point.id) && std::find(hidden.begin(), hidden.end(), point.id) == hidden.end()) {
            Offer(point.at, {point.at, point.id});
        }
    }
    if (best_.point != 0) {
        return best_;
    }
    if (SketchCanvas::Snap origin; canvas_.snaps_.ends) {
        origin.origin = true;
        if (Offer({}, origin)) {
            return best_;
        }
    }
    OfferCurves();
    OfferCrossings();
    if (reach_ < limit_) {
        return best_;
    }
    if (canvas_.snaps_.model) {
        if (const auto* on = OfferModel()) {
            best_.edge = std::make_shared<const sketch::ProjectedEdge2D>(*on);
            return best_;
        }
    }
    if (!canvas_.snaps_.curves) {
        return free;
    }
    SketchCanvas::Snap along = canvas_.PickAt(screen_);
    if (along.point != 0 || along.origin || along.middle) { // Those are off, but the curve is not.
        along = {free.at, 0, canvas_.CurveAt(screen_)};
        if (const auto* curve = document::FindCurve(*drawn_, along.curve)) {
            along.at = PlaceOn(document::GeometryOf(*drawn_, *curve), free.at);
        }
    }
    return along;
}

bool SnapSearch::Offer(const Vec2& at, const SketchCanvas::Snap& snap) {
    // What comes first wins when two are at the same place.
    if (const double distance = Distance(canvas_.ToScreen(at), screen_); distance < reach_ - (reach_ < limit_ ? 0.5 : 0.0)) {
        reach_ = distance;
        best_ = snap;
        best_.at = at;
    }
    return reach_ < limit_;
}

void SnapSearch::OfferCurves() {
    for (const auto& curve : drawn_->curves) {
        const bool isAxis = SketchCanvas::IsEndless(curve);
        auto shape = document::GeometryOf(*drawn_, curve);
        const auto samples = isAxis ? canvas_.WholeAxis(curve) : kernel::SampleCurve(shape, 96);
        if (canvas_.PixelsTo(samples, screen_) >= limit_) {
            continue;
        }
        SketchCanvas::Snap snap;
        snap.curve = curve.id;
        if (shape.kind == SketchCurveKind::Line && !isAxis && canvas_.snaps_.middles) {
            snap.middle = true;
            Offer(Middle(shape.points[0], shape.points[1]), snap);
            snap.middle = false;
        }
        if (IsRound(shape) && canvas_.snaps_.quadrants) {
            const Vec2& center = shape.points[0];
            const double radius = RadiusOf(shape);
            for (const auto& way : {Vec2{1.0, 0.0}, Vec2{0.0, 1.0}, Vec2{-1.0, 0.0}, Vec2{0.0, -1.0}}) {
                const Vec2 at{center.u + radius * way.u, center.v + radius * way.v};
                snap.level = way.v == 0.0;
                snap.upright = way.u == 0.0;
                if (IsWithin(shape, at)) {
                    Offer(at, snap);
                }
            }
        }
        if (isAxis) {
            shape.points = samples;
        }
        nearby_.emplace_back(curve.id, std::move(shape));
    }
}

void SnapSearch::OfferCrossings() {
    for (std::size_t i = 0; canvas_.snaps_.crossings && i < nearby_.size(); ++i) {
        for (std::size_t k = i + 1; k < nearby_.size(); ++k) {
            const auto a = kernel::SampleCurve(nearby_[i].second, 96);
            const auto b = kernel::SampleCurve(nearby_[k].second, 96);
            for (std::size_t m = 1; m < a.size(); ++m) {
                for (std::size_t n = 1; n < b.size(); ++n) {
                    auto at = Crossing(a[m - 1], a[m], b[n - 1], b[n]);
                    if (!at || Distance(canvas_.ToScreen(*at), screen_) >= limit_) {
                        continue;
                    }
                    for (int step = 0; step < 60; ++step) { // From the corners of the samples to the curves
                        at = PlaceOn(nearby_[k].second, PlaceOn(nearby_[i].second, *at));
                    }
                    SketchCanvas::Snap snap;
                    snap.curve = nearby_[i].first;
                    snap.crossing = nearby_[k].first;
                    Offer(*at, snap);
                }
            }
        }
    }
}

const sketch::ProjectedEdge2D* SnapSearch::OfferModel() {
    const sketch::ProjectedEdge2D* on = nullptr;
    for (const auto& edge : canvas_.model_) {
        SketchCanvas::Snap snap;
        const auto take = [&](const Vec2& at) {
            const double before = reach_;
            Offer(at, snap);
            on = reach_ < before ? &edge : on;
        };
        using Kind = sketch::ProjectedCurveKind;
        if (!edge.valid || edge.kind == Kind::Point) {
            continue;
        }
        const bool isRound = edge.kind == Kind::Arc || edge.kind == Kind::Circle;
        if (canvas_.snaps_.ends && edge.kind == Kind::Polyline && !edge.points.empty()) {
            take(edge.points.front());
            take(edge.points.back());
        } else if (canvas_.snaps_.ends && edge.kind != Kind::Circle) {
            take(edge.start);
            take(edge.end);
        }
        if (canvas_.snaps_.centers && isRound) {
            take(edge.center);
        }
        if (canvas_.snaps_.middles && edge.kind == Kind::Line) {
            snap.middle = true;
            take(Middle(edge.start, edge.end));
        }
    }
    return on;
}

SketchCanvas::Snap SketchCanvas::SnapAt(const QPointF& screen) const {
    return SnapSearch(*this, screen).Run();
}

bool SketchCanvas::IsCenter(int point) const {
    const auto& curves = editor_.Data().curves;
    const auto isOn = [&](const auto& curve, std::size_t from, std::size_t to) {
        return std::find(curve.points.begin() + static_cast<std::ptrdiff_t>(from), curve.points.begin() + static_cast<std::ptrdiff_t>(std::min(to, curve.points.size())), point) !=
               curve.points.begin() + static_cast<std::ptrdiff_t>(std::min(to, curve.points.size()));
    };
    const auto hasCenter = [](const auto& curve) {
        return curve.kind == SketchCurveKind::Circle || curve.kind == SketchCurveKind::Arc || curve.kind == SketchCurveKind::Ellipse;
    };
    const bool isCenter = std::any_of(curves.begin(), curves.end(), [&](const auto& c) { return hasCenter(c) && isOn(c, 0, 1); });
    return isCenter && std::none_of(curves.begin(), curves.end(), [&](const auto& c) { return isOn(c, hasCenter(c) ? 1 : 0, c.points.size()); });
}

QString SketchCanvas::NameOf(const Snap& snap) const {
    if (snap.origin) {
        return tr("Origin");
    }
    if (snap.middle) {
        return tr("Midpoint");
    }
    if (snap.crossing != 0) {
        return tr("Intersection");
    }
    if (snap.level || snap.upright) {
        return tr("Quadrant");
    }
    if (snap.edge) {
        using Kind = sketch::ProjectedCurveKind;
        const bool isRound = snap.edge->kind == Kind::Arc || snap.edge->kind == Kind::Circle;
        return isRound && Distance(snap.edge->center, snap.at) < 1.0e-9 ? tr("Center") : tr("Corner");
    }
    if (snap.point != 0) {
        return IsCenter(snap.point) ? tr("Center") : tr("Endpoint");
    }
    return {};
}

void SketchCanvas::DrawSnap(QPainter& painter, const Snap& snap, bool named) const {
    const QString name = NameOf(snap);
    if (name.isEmpty() && snap.curve == 0) {
        return;
    }
    const QColor green(CurrentTheme().dark ? QStringLiteral("#4ade80") : QStringLiteral("#16a34a"));
    painter.setPen(QPen(green, 2.0));
    painter.setBrush(Qt::NoBrush);
    const QPointF at = ToScreen(snap.at);
    if (snap.edge) { // The edge that comes along
        painter.setPen(QPen(green, 1.5, Qt::DashLine));
        DrawEdge(painter, *snap.edge);
        painter.setPen(QPen(green, 2.0));
    }
    if (snap.middle) {
        painter.drawPolygon(QPolygonF{at + QPointF(0.0, -7.0), at + QPointF(7.0, 5.0), at + QPointF(-7.0, 5.0)});
    } else if (snap.crossing != 0) {
        painter.drawLine(at + QPointF(-6.0, -6.0), at + QPointF(6.0, 6.0));
        painter.drawLine(at + QPointF(-6.0, 6.0), at + QPointF(6.0, -6.0));
    } else if (snap.level || snap.upright) {
        painter.drawPolygon(QPolygonF{at + QPointF(0.0, -7.0), at + QPointF(7.0, 0.0), at + QPointF(0.0, 7.0), at + QPointF(-7.0, 0.0)});
    } else if (snap.origin || name.isEmpty() || name == tr("Center")) {
        painter.drawEllipse(at, 6.0, 6.0);
    } else {
        painter.drawRect(QRectF(at.x() - 6.0, at.y() - 6.0, 12.0, 12.0));
    }
    if (named && !name.isEmpty()) {
        DrawName(painter, at, name);
    }
}

void SketchCanvas::DrawName(QPainter& painter, const QPointF& at, const QString& name) const {
    const QFontMetricsF metrics(font());
    const QRectF box(at.x() - 12.0 - metrics.horizontalAdvance(name) - 8.0, at.y() - 12.0 - metrics.height(), metrics.horizontalAdvance(name) + 8.0,
                     metrics.height() + 2.0);
    painter.setPen(Qt::NoPen);
    painter.setBrush(CurrentTheme().surface);
    painter.drawRoundedRect(box, 3.0, 3.0);
    painter.setPen(CurrentTheme().text);
    painter.drawText(box, Qt::AlignCenter, name);
    painter.setBrush(Qt::NoBrush);
}

// --- What a click would take ---

std::optional<std::size_t> SketchCanvas::EdgeAt(const QPointF& screen) const {
    std::optional<std::size_t> nearest;
    double reach = reach_ * kPointReach;
    for (std::size_t i = 0; i < model_.size(); ++i) {
        const auto samples = SamplesOf(model_[i]);
        if (samples.empty()) {
            continue;
        }
        if (const double distance = PixelsTo(samples, screen); distance < reach) {
            reach = distance;
            nearest = i;
        }
    }
    return nearest;
}

SketchCanvas::Hover SketchCanvas::ProjectableAt(const QPointF& screen) const {
    Hover out;
    // Points come before edges: a part often has a corner at the origin.
    out.datum = DatumAt(screen);
    if (out.datum && datums_[*out.datum].trace == sketch::ProjectedDatum::Trace::Point) {
        return out;
    }
    out.axis = AxisAt(screen);
    if (out.axis == Axis::Origin) {
        out.datum.reset();
        return out;
    }
    if (const auto edge = EdgeAt(screen)) {
        out = {};
        out.edges = {*edge};
        return out;
    }
    if (out.axis != Axis::None) {
        out.datum.reset();
    }
    if (out.datum || out.axis != Axis::None || !faceFinder_) {
        return out;
    }
    for (const auto& [body, edge] : faceFinder_(screen)) {
        for (std::size_t i = 0; i < model_.size(); ++i) {
            if (model_[i].bodyId == body && model_[i].edgeId == edge && model_[i].kind != sketch::ProjectedCurveKind::Point) {
                out.edges.push_back(i);
            }
        }
    }
    return out;
}

SketchCanvas::Axis SketchCanvas::AxisAt(const QPointF& screen) const {
    const auto at = ToSketch(screen);
    if (!at) {
        return Axis::None;
    }
    const auto isNear = [&](const Vec2& place) { return Distance(ToScreen(place), screen) < reach_ * kPointReach; };
    return isNear({}) ? Axis::Origin : isNear({0.0, at->v}) ? Axis::Second : isNear({at->u, 0.0}) ? Axis::First : Axis::None;
}

void SketchCanvas::HoverOver(const QPointF& screen) {
    Hover next;
    const auto take = [&next](const Snap& snap) {
        next.point = snap.point;
        next.curve = snap.point == 0 ? snap.curve : 0;
    };
    const int typed = sizeBoxFor_ != 0 ? sizeBoxFor_ : nameTakerFor_;
    if (tool_ == Tool::Select || WantsName()) {
        for (const auto& label : Labels()) {
            if (label.box.contains(screen) && (!WantsName() || (label.isDimension && label.constraint != typed))) {
                next.constraint = label.constraint;
                break;
            }
        }
    }
    if (next.constraint == 0 && !WantsName() && ToSketch(screen)) {
        switch (tool_) {
        case Tool::Select:
            take(PickAt(screen));
            if (next.point == 0 && next.curve == 0) {
                if (const auto* text = TextAt(screen)) {
                    next.point = text->anchor;
                }
            }
            break;
        case Tool::Dimension:
        case Tool::Constrain: take(PickAt(screen)); break;
        case Tool::Fillet:
        case Tool::Chamfer: next.point = PickAt(screen).point; break;
        case Tool::Trim:
        case Tool::Extend:
        case Tool::Split:
        case Tool::CircleTangent: next.curve = CurveAt(screen); break;
        case Tool::Project:
            next = ProjectableAt(screen);
            break;
        default: take(SnapAt(screen)); break; // Those that draw
        }
    }
    if (next == hover_) {
        return;
    }
    hover_ = std::move(next);
    QString tip;
    for (const auto& c : editor_.Data().constraints) {
        if (c.id == hover_.constraint && document::IsDimension(c.kind)) {
            tip = QString::fromStdString(document::SizeName(c)) + QStringLiteral(" = ") + (c.formula.empty() ? SizeText(c) : QString::fromStdString(c.formula));
        }
    }
    setToolTip(tip);
    update();
}

void SketchCanvas::leaveEvent(QEvent* event) {
    QWidget::leaveEvent(event);
    hover_ = {};
    setToolTip({});
    update();
}

void SketchCanvas::DrawHover(QPainter& painter) const {
    QColor glow = CurrentTheme().dark ? QColor(0xff, 0xc2, 0x4d) : QColor(0xff, 0x9a, 0x1f);
    glow.setAlpha(130);
    painter.save();
    painter.setPen(QPen(glow, 9.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);
    if (const auto* curve = document::FindCurve(editor_.Data(), hover_.curve)) {
        if (IsEndless(*curve)) {
            painter.drawPath(PathThrough(WholeAxis(*curve)));
        } else {
            DrawCurve(painter, document::GeometryOf(editor_.Data(), *curve));
        }
    }
    for (const std::size_t edge : hover_.edges) {
        if (edge < model_.size()) {
            DrawEdge(painter, model_[edge]);
        }
    }
    if (hover_.datum) {
        DrawDatumHover(painter, *hover_.datum);
    }
    const double reach = AxisReach();
    if (hover_.axis == Axis::First) {
        painter.drawPath(PathThrough({{-reach, 0.0}, {reach, 0.0}}));
    } else if (hover_.axis == Axis::Second) {
        painter.drawPath(PathThrough({{0.0, -reach}, {0.0, reach}}));
    }
    painter.setPen(Qt::NoPen);
    painter.setBrush(glow);
    if (hover_.axis == Axis::Origin) {
        painter.drawEllipse(ToScreen({}), 9.0, 9.0);
    }
    if (const auto* point = document::FindPoint(editor_.Data(), hover_.point)) {
        painter.drawEllipse(ToScreen(point->at), 9.0, 9.0);
    }
    painter.restore();
}

} // namespace spark3d::ui::desktop
