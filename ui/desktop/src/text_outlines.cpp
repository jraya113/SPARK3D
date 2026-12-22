#include "text_outlines.hpp"

#include <QFont>
#include <QFontMetricsF>
#include <QPainterPath>

#include <cmath>

namespace spark3d::ui::desktop {

namespace {

QPainterPath PathOf(const QString& text, const QString& family, int pixels, double& capital) {
    QFont font(family);
    font.setPixelSize(pixels);
    font.setHintingPreference(QFont::PreferNoHinting);
    capital = QFontMetricsF(font).capHeight();
    QPainterPath path;
    path.setFillRule(Qt::WindingFill);
    path.addText(0.0, 0.0, font, text);
    return path;
}

/// Some fonts build a letter from strokes that cross each other.
bool HasCrossingLoops(const QPainterPath& path) {
    std::vector<QPainterPath> loops;
    for (const auto& polygon : path.toSubpathPolygons()) {
        loops.emplace_back();
        loops.back().addPolygon(polygon);
    }
    for (std::size_t i = 0; i < loops.size(); ++i) {
        for (std::size_t j = i + 1; j < loops.size(); ++j) {
            if (loops[i].boundingRect().intersects(loops[j].boundingRect()) && loops[i].intersects(loops[j]) &&
                !loops[i].contains(loops[j]) && !loops[j].contains(loops[i])) {
                return true;
            }
        }
    }
    return false;
}

} // namespace

std::vector<kernel::ProfileCurve> TextOutlines(const QString& text, const QString& family, double height) {
    constexpr int kPixels = 1000; // Large, so that rounding to pixels does not show
    constexpr int kFewPixels = 60;
    constexpr int kPiecesPerCurve = 4;
    double capital = 0.0;
    QPainterPath path = PathOf(text, family, kPixels, capital);
    if (HasCrossingLoops(path)) {
        // Only the outside of the strokes counts. Finding it turns curves into short lines, and the
        // number of those grows with the size.
        path = PathOf(text, family, kFewPixels, capital).simplified();
    }
    if (capital <= 0.0 || height <= 0.0) {
        return {};
    }

    const double scale = height / capital;
    const double shortest = 1.0e-4 * height;
    const auto place = [&](const QPointF& p) { return kernel::Vec2{p.x() * scale, -p.y() * scale}; };
    const auto apart = [&](const kernel::Vec2& a, const kernel::Vec2& b) { return std::hypot(a.u - b.u, a.v - b.v) > shortest; };

    std::vector<kernel::ProfileCurve> out;
    kernel::Vec2 first{};
    kernel::Vec2 at{};
    const auto lineTo = [&](const kernel::Vec2& to) {
        if (apart(at, to)) {
            out.push_back({kernel::SketchCurveKind::Line, {at, to}, 0.0});
            at = to;
        }
    };
    std::size_t loopStart = 0;
    const auto closeLoop = [&]() {
        if (out.size() > loopStart) {
            if (apart(at, first)) {
                lineTo(first);
            } else {
                out.back().points.back() = first; // Exactly closed
            }
        }
        loopStart = out.size();
    };
    for (int i = 0; i < path.elementCount(); ++i) {
        const auto element = path.elementAt(i);
        if (element.type == QPainterPath::MoveToElement) {
            closeLoop();
            first = at = place(element);
        } else if (element.type == QPainterPath::LineToElement) {
            lineTo(place(element));
        } else if (element.type == QPainterPath::CurveToElement) {
            const kernel::Vec2 a = at;
            const kernel::Vec2 b = place(element);
            const kernel::Vec2 c = place(path.elementAt(i + 1));
            const kernel::Vec2 d = place(path.elementAt(i + 2));
            i += 2;
            if (!apart(a, d)) {
                continue;
            }
            kernel::ProfileCurve curve{kernel::SketchCurveKind::Spline, {a}, 0.0};
            for (int k = 1; k < kPiecesPerCurve; ++k) {
                const double t = static_cast<double>(k) / kPiecesPerCurve;
                const double s = 1.0 - t;
                curve.points.push_back({s * s * s * a.u + 3 * s * s * t * b.u + 3 * s * t * t * c.u + t * t * t * d.u,
                                        s * s * s * a.v + 3 * s * s * t * b.v + 3 * s * t * t * c.v + t * t * t * d.v});
            }
            curve.points.push_back(d);
            out.push_back(std::move(curve));
            at = d;
        }
    }
    closeLoop();
    return out;
}

} // namespace spark3d::ui::desktop
