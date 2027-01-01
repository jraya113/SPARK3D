// Painting the open sketch.
#include "sketch_canvas.hpp"

#include "sketch_canvas_parts.hpp"
#include "spark3d/ui/icons/icon_library.hpp"
#include "spark3d/viewport/viewport_widget.hpp"
#include "theme.hpp"

#include <QPainter>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>

namespace spark3d::ui::desktop {

using namespace detail;
using document::SketchConstraint;
using document::SketchConstraintKind;
using kernel::ProfileCurve;
using kernel::SketchCurveKind;
using kernel::Vec2;
using kernel::Vec3;

namespace {

constexpr double kSign = 18.0; // Pixels: a constraint in the sketch

/// The button in the ribbon that makes such a constraint has the same picture.
QString IconOf(SketchConstraintKind kind) {
    switch (kind) {
    case SketchConstraintKind::Horizontal: return QStringLiteral("horizontal");
    case SketchConstraintKind::Vertical: return QStringLiteral("vertical");
    case SketchConstraintKind::Parallel: return QStringLiteral("parallel");
    case SketchConstraintKind::Perpendicular: return QStringLiteral("perpendicular");
    case SketchConstraintKind::Tangent: return QStringLiteral("tangent");
    case SketchConstraintKind::Concentric: return QStringLiteral("concentric");
    case SketchConstraintKind::Equal: return QStringLiteral("equal");
    case SketchConstraintKind::Symmetric: return QStringLiteral("symmetric");
    case SketchConstraintKind::Midpoint: return QStringLiteral("sketch-midpoint");
    case SketchConstraintKind::Fixed: return QStringLiteral("fix-point");
    case SketchConstraintKind::Coincident:
    case SketchConstraintKind::PointOnCurve: return QStringLiteral("coincident");
    default: return {};
    }
}

/// The colors of what is drawn in a sketch
struct Inks {
    QColor selected{QStringLiteral("#ea580c")};
    QColor projected;
    QColor loose;
    QColor loosePoint;
    QColor held;
    double looseWidth;

    explicit Inks(const Theme& theme)
        : projected(theme.sketchOutside),
          loose(theme.sketchFree),
          loosePoint(theme.sketchPoint),
          held(theme.sketchHeld),
          looseWidth(theme.freeWidth) {}

    /// Each part of a sketch tells for itself whether it can still move.
    const QColor& Of(const std::set<int>& isFree, int id) const { return isFree.contains(id) ? loose : held; }
    const QColor& OfPoint(const std::set<int>& isFree, int id) const { return isFree.contains(id) ? loosePoint : held; }
};

} // namespace

void SketchCanvas::DrawEdge(QPainter& painter, const sketch::ProjectedEdge2D& edge) const {
    DrawCurve(painter, CurveOf(edge));
}

void SketchCanvas::DrawCurve(QPainter& painter, const ProfileCurve& curve) const {
    const auto samples = kernel::SampleCurve(curve, 72);
    painter.drawPath(PathThrough(samples));
}

std::vector<SketchCanvas::Label> SketchCanvas::Labels() const {
    const auto& drawn = editor_.Data();
    std::vector<Label> out;
    std::map<int, int> glyphsOn;
    const auto point = [&](int id) { return document::FindPoint(drawn, id)->at; };
    const auto shape = [&](int id) { return document::GeometryOf(drawn, *document::FindCurve(drawn, id)); };
    const auto onCurve = [&](int id) {
        const auto samples = kernel::SampleCurve(shape(id), 8);
        return samples.size() == 2 ? Middle(samples[0], samples[1]) : samples[samples.size() / 3];
    };
    const QFontMetricsF metrics(font());
    const auto addSize = [&](const SketchConstraint& c, const QPointF& at) {
        // While a size is typed, the others show the names that its formula can use.
        const QString text = WantsName() ? QString::fromStdString(document::SizeName(c)) + QStringLiteral(" = ") + SizeText(c) : SizeText(c);
        const double wide = std::max(metrics.horizontalAdvance(text) + 6.0, 14.0);
        out.push_back({c.id, QRectF(at.x() - 0.5 * wide, at.y() - 8.0, wide, 16.0), text, true});
    };
    for (const auto& c : drawn.constraints) {
        if (document::IsDimension(c.kind)) {
            addSize(c, LayOut(c).label);
            continue;
        }
        if (!constraintsShown_) {
            continue;
        }
        const int carrier = c.curves.empty() ? -c.points[0] : c.curves[0];
        const QPointF at = ToScreen(c.curves.empty() || c.kind == SketchConstraintKind::PointOnCurve ||
                                        c.kind == SketchConstraintKind::Midpoint
                                        ? point(c.points[0])
                                        : onCurve(c.curves[0]));
        const QPointF center = at + QPointF(16.0 + (kSign + 2.0) * glyphsOn[carrier]++, 15.0);
        out.push_back({c.id, QRectF(center.x() - 0.5 * kSign, center.y() - 0.5 * kSign, kSign, kSign), {}, false, IconOf(c.kind)});
    }
    return out;
}

double SketchCanvas::AxisReach() const {
    const auto length = [](const std::array<double, 3>& a, const Vec3& b) {
        return std::hypot(a[0] - b.x, a[1] - b.y, a[2] - b.z);
    };
    return 10.0 * (length(camera_.position, plane_.origin) + length(camera_.focalPoint, plane_.origin) +
                   camera_.parallelScale);
}

void SketchCanvas::DrawPreview(QPainter& painter) const {
    if (!ToSketch(cursor_) || tool_ == Tool::Select || tool_ == Tool::Project || tool_ == Tool::Trim || tool_ == Tool::Extend ||
        tool_ == Tool::Split) {
        return;
    }
    if (tool_ == Tool::Fillet || tool_ == Tool::Chamfer) {
        if (const Snap corner = PickAt(cursor_); corner.point != 0) {
            painter.setPen(QPen(CurrentTheme().accent, 1.5));
            painter.drawEllipse(ToScreen(corner.at), 7.0, 7.0);
        }
        return;
    }
    const bool isShape = CurrentShape().has_value();
    const bool draws = isShape || IsSplineTool() || tool_ == Tool::Point || tool_ == Tool::Text;
    const Snap end = isShape ? Aim(cursor_) : draws ? SnapAt(cursor_) : PickAt(cursor_);
    DrawSnap(painter, end, draws);
    if (isShape) {
        DrawShapePreview(painter, end);
        DrawSizes(painter, end.at);
    } else if (IsSplineTool() && !clicks_.empty()) {
        painter.setPen(QPen(CurrentTheme().accent, 1.2, Qt::DashLine));
        std::vector<Vec2> through;
        for (const auto& click : clicks_) {
            through.push_back(click.at);
        }
        through.push_back(end.at);
        DrawCurve(painter, {tool_ == Tool::ControlSpline ? SketchCurveKind::ControlSpline : SketchCurveKind::Spline, through, 0.0});
        if (tool_ == Tool::ControlSpline) {
            painter.setPen(QPen(CurrentTheme().faintText, 1.0, Qt::DotLine));
            painter.drawPath(PathThrough(through));
        }
    }
}

void SketchCanvas::paintEvent(QPaintEvent*) {
    PlaceSizeBox(); // The view may have moved.
    QPainter painter(this);
    Paint(painter);
}

void SketchCanvas::PaintCopy(QPainter& painter, const QSize& wanted) {
    if (size() != wanted) {
        resize(wanted);
        if (!view_ && !fitted_) {
            FitAll(); // A hidden widget hears of its new size only when it is shown.
        }
    }
    painter.setFont(font());
    Paint(painter);
}

const QImage& SketchCanvas::SignOf(const QString& icon, double ratio) {
    const auto theme = icons::DesktopIconTheme();
    const int pixels = static_cast<int>(std::ceil((kSign - 2.0) * ratio));
    const QString key = QStringLiteral("%1/%2/%3").arg(icon).arg(static_cast<int>(theme)).arg(pixels);
    auto& picture = signs_[key];
    if (picture.isNull()) {
        picture = icons::RenderIcon(icon, theme, pixels);
    }
    return picture;
}

void SketchCanvas::DrawImages(QPainter& painter) {
    const auto& drawn = editor_.Data();
    std::erase_if(images_, [&](const auto& known) {
        return std::none_of(drawn.images.begin(), drawn.images.end(), [&](const auto& i) { return i.id == known.first; });
    });
    for (const auto& image : drawn.images) {
        auto& [bytes, picture] = images_[image.id];
        if (bytes != image.data) {
            bytes = image.data;
            picture = QImage::fromData(QByteArrayView(bytes->data(), static_cast<qsizetype>(bytes->size())));
        }
        const auto* line = document::FindCurve(drawn, image.line);
        if (!line || picture.isNull()) {
            continue;
        }
        const auto ends = document::GeometryOf(drawn, *line).points;
        const Vec2 side{ends[1].u - ends[0].u, ends[1].v - ends[0].v};
        const Vec2 up{-side.v * image.aspect, side.u * image.aspect};
        const QTransform& lens = Lens();
        const auto isBehind = [&](const Vec2& at) { return lens.m13() * at.u + lens.m23() * at.v + lens.m33() < kNearest; };
        if (isBehind(ends[0]) || isBehind(ends[1]) || isBehind({ends[0].u + up.u, ends[0].v + up.v}) ||
            isBehind({ends[1].u + up.u, ends[1].v + up.v})) {
            continue;
        }
        // The first row of the picture is its upper edge.
        const double w = picture.width();
        const double h = picture.height();
        const QTransform place(side.u / w, side.v / w, -up.u / h, -up.v / h, ends[0].u + up.u, ends[0].v + up.v);
        painter.save();
        painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
        painter.setOpacity(image.opacity);
        painter.setTransform(place * lens, true);
        painter.drawImage(QPointF(0.0, 0.0), picture);
        painter.restore();
    }
}

void SketchCanvas::DrawCurves(QPainter& painter) const {
    const Theme& theme = CurrentTheme();
    const Inks inks(theme);
    const auto& drawn = editor_.Data();
    const auto& freedom = editor_.Freedom();
    painter.setBrush(Qt::NoBrush);
    for (const auto& curve : drawn.curves) {
        const bool isSelected = Contains(selection_.curves, curve.id);
        if (sketch::SketchEditor::IsAxisLine(curve)) { // Drawn with the axes, unless it is selected
            if (isSelected) {
                painter.setPen(QPen(inks.selected, 3.0));
                painter.drawPath(PathThrough(WholeAxis(curve)));
            }
            continue;
        }
        painter.setPen(QPen(isSelected ? inks.selected : curve.fixed ? inks.projected
                                                                     : inks.Of(freedom.curves, curve.id),
                            isSelected ? 3.0 : freedom.curves.contains(curve.id) ? inks.looseWidth
                                                                                 : 2.0,
                            curve.centerline ? Qt::DashDotLine : curve.construction ? Qt::DashLine
                                                                                    : Qt::SolidLine));
        if (sketch::SketchEditor::IsDatumLine(curve)) {
            painter.drawPath(PathThrough(WholeAxis(curve)));
            continue;
        }
        DrawCurve(painter, document::GeometryOf(drawn, curve));
        if (curve.kind == SketchCurveKind::ControlSpline) {
            painter.setPen(QPen(theme.faintText, 1.0, Qt::DotLine));
            painter.drawPath(PathThrough(document::GeometryOf(drawn, curve).points));
        }
    }
}

void SketchCanvas::DrawPoints(QPainter& painter) const {
    const Inks inks(CurrentTheme());
    const auto& drawn = editor_.Data();
    const auto& freedom = editor_.Freedom();
    for (const auto& text : drawn.texts) {
        const QColor color = Contains(selection_.points, text.anchor) ? inks.selected : inks.Of(freedom.points, text.anchor);
        painter.setPen(QPen(color, 1.0));
        painter.setBrush(QColor(color.red(), color.green(), color.blue(), 60));
        painter.drawPath(PathOf(text));
    }
    for (const auto& at : document::LoosePointsOf(drawn)) {
        const auto mark = std::find_if(drawn.points.begin(), drawn.points.end(), [&](const auto& p) { return p.at.u == at.u && p.at.v == at.v; });
        painter.setPen(QPen(mark == drawn.points.end() ? inks.loosePoint : inks.OfPoint(freedom.points, mark->id), 1.5));
        const QPointF center = ToScreen(at); // A cross, so that it stands out from the ends of lines
        painter.drawLine(center - QPointF(6.0, 0.0), center + QPointF(6.0, 0.0));
        painter.drawLine(center - QPointF(0.0, 6.0), center + QPointF(0.0, 6.0));
    }
    painter.setPen(Qt::NoPen);
    const auto hidden = document::HiddenPointsOf(drawn);
    for (const auto& point : drawn.points) {
        if (IsAxisEnd(point.id) || Contains(hidden, point.id)) {
            continue;
        }
        const bool isSelected = Contains(selection_.points, point.id);
        painter.setBrush(isSelected ? inks.selected : point.fixed ? inks.projected
                                                                  : inks.OfPoint(freedom.points, point.id));
        painter.drawEllipse(ToScreen(point.at), isSelected ? 5.0 : 3.0, isSelected ? 5.0 : 3.0);
    }
}

void SketchCanvas::DrawLabels(QPainter& painter) {
    const Theme& theme = CurrentTheme();
    const Inks inks(theme);
    for (const auto& label : Labels()) {
        const bool isSelected = Contains(selection_.constraints, label.constraint);
        const bool isHovered = hover_.constraint == label.constraint;
        painter.setPen(isSelected ? QPen(inks.selected, 2.0) : isHovered ? QPen(theme.accent, 2.0) : QPen(theme.faintText, 1.0));
        painter.setBrush(isHovered ? theme.hover : label.isDimension ? theme.field : theme.surface);
        painter.drawRoundedRect(label.box, 3.0, 3.0);
        if (!label.icon.isEmpty()) {
            const double ratio = painter.device() ? painter.device()->devicePixelRatioF() : 1.0;
            painter.drawImage(label.box.adjusted(1.0, 1.0, -1.0, -1.0), SignOf(label.icon, ratio));
            continue;
        }
        painter.setPen(isSelected ? inks.selected : theme.text);
        painter.drawText(label.box, Qt::AlignCenter, label.text);
    }
}

void SketchCanvas::Paint(QPainter& painter) {
    painter.setRenderHint(QPainter::Antialiasing, true);
    const Theme& theme = CurrentTheme();
    if (!view_) {
        painter.fillRect(rect(), theme.canvasBottom.lighter(theme.dark ? 60 : 102));
    }

    DrawImages(painter);

    painter.setPen(QPen(theme.dark ? QColor(0xc8, 0x55, 0x55) : QColor(0xd9, 0x4a, 0x4a), 1.2));
    const double reach = AxisReach();
    painter.drawPath(PathThrough({{-reach, 0.0}, {reach, 0.0}}));
    painter.setPen(QPen(theme.dark ? QColor(0x46, 0xa8, 0x62) : QColor(0x2e, 0x9e, 0x4f), 1.2));
    painter.drawPath(PathThrough({{0.0, -reach}, {0.0, reach}}));

    if (tool_ == Tool::Project || !view_) {
        painter.setPen(QPen(tool_ == Tool::Project ? theme.faintText : theme.border, 1.2));
        for (const auto& edge : model_) {
            DrawEdge(painter, edge);
        }
    }
    if (tool_ == Tool::Project) {
        DrawDatums(painter);
    }
    DrawHover(painter);

    DrawCurves(painter);
    DrawPoints(painter);

    painter.setBrush(Qt::NoBrush);
    if (openEndsShown_) {
        painter.setPen(QPen(theme.dark ? QColor(0xff, 0x7a, 0x7a) : QColor(0xd3, 0x2f, 0x2f), 2.5));
        for (const auto& at : editor_.OpenEnds()) {
            painter.drawEllipse(ToScreen(at), 9.0, 9.0);
        }
    }
    DrawDimensions(painter);
    DrawLabels(painter);

    DrawMarks(painter);
    painter.setBrush(Qt::NoBrush);
    DrawPreview(painter);
    if (boxFrom_ && dragging_) {
        painter.setPen(QPen(CurrentTheme().accent, 1.0, Qt::DashLine));
        painter.drawRect(QRectF(*boxFrom_, cursor_).normalized());
    }
}

} // namespace spark3d::ui::desktop
