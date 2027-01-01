// Painting the sheet with its highlights.
#include "drawing_canvas.hpp"

#include "sheet_painter.hpp"
#include "theme.hpp"

#include <QPainter>

#include <algorithm>
#include <cmath>

namespace spark3d::ui::desktop {

using drawing::Anchor;
using drawing::View;
using drawing::ViewKind;
using Tool = DrawingCanvas::Tool;

void DrawingCanvas::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    Paint(painter);
}

void DrawingCanvas::PaintCopy(QPainter& painter, const QSize& wanted) {
    if (size() != wanted) {
        resize(wanted);
        if (fitted_) {
            FitAll(); // A hidden widget hears of its new size only when it is shown.
        }
    }
    painter.setFont(font());
    Paint(painter);
}

void DrawingCanvas::PaintSelection(QPainter& painter, const SheetLook& look, const QColor& chosen, const QColor& under, const QRectF& paper) {
    painter.save();
    painter.translate(origin_);
    painter.scale(scale_, scale_);
    PaintSheet(painter, graphics_, look);
    painter.restore();

    painter.setBrush(Qt::NoBrush);
    if (const View* view = drawing::FindView(CurrentSheet(), selected_); view && !preview_) {
        const auto geometry = GeometryOf(*view);
        painter.setPen(QPen(chosen, 1.0, Qt::DashLine));
        painter.drawRect(QRectF(ToScreen(drawing::ToSheet(*view, geometry->low)), ToScreen(drawing::ToSheet(*view, geometry->high)))
                             .normalized()
                             .adjusted(-8, -8, 8, 8));
    }
    // The frame that a view is dragged with
    if (const View* view = drawing::FindView(CurrentSheet(), hovered_); view && view->id != selected_ && !preview_) {
        painter.setPen(QPen(under, 1.0, Qt::DotLine));
        painter.drawRect(FrameAround(*view));
    }
    if (const auto& sheet = CurrentSheet(); sheet.views.empty() && sheet.tables.empty() && sheet.sketches.empty() && sheet.pictures.empty() && !preview_) {
        painter.setPen(QColor(0x5b, 0x64, 0x70));
        painter.drawText(paper, Qt::AlignCenter, tr("Use Base View to put the model on this sheet."));
    }
}

void DrawingCanvas::PaintTool(const View* view, QPainter& painter, const QColor& chosen, const QColor& under) {
    if (view && (tool_ == Tool::Detail || tool_ == Tool::Leader) && clicks_.size() == 1) {
        const QPointF first = ToScreen(drawing::ToSheet(*view, clicks_[0]));
        painter.setPen(QPen(chosen, 1.5, Qt::DashLine));
        if (tool_ == Tool::Detail) {
            const QPointF way = ToScreen(cursor_) - first;
            const double radius = std::hypot(way.x(), way.y());
            if (rectangularDetails_) {
                painter.drawRect(QRectF(first - way, first + way).normalized());
            } else {
                painter.drawEllipse(first, radius, radius);
            }
        } else {
            painter.drawLine(first, ToScreen(cursor_));
        }
    }
    if (tool_ == Tool::Break && view && !clicks_.empty()) { // Marks what is left out.
        const auto geometry = GeometryOf(*view);
        const QPointF first = ToScreen(drawing::ToSheet(*view, clicks_[0]));
        const QPointF now = ToScreen(cursor_);
        const QRectF whole = QRectF(ToScreen(drawing::ToSheet(*view, geometry->low)), ToScreen(drawing::ToSheet(*view, geometry->high))).normalized().adjusted(-8, -8, 8, 8);
        const bool upright = std::abs(now.x() - first.x()) >= std::abs(now.y() - first.y());
        const QRectF part = upright ? QRectF(QPointF(first.x(), whole.top()), QPointF(now.x(), whole.bottom()))
                                    : QRectF(QPointF(whole.left(), first.y()), QPointF(whole.right(), now.y()));
        QColor tint = chosen;
        tint.setAlpha(50);
        painter.fillRect(part.normalized(), tint);
    }
    if (tool_ == Tool::Section && view && GoesOnCutting(cursor_)) {
        painter.setPen(QPen(chosen, 1.5));
        painter.drawRect(QRectF(ToScreen(drawing::ToSheet(*view, SnapCut(*view, cursor_))) - QPointF(4, 4), QSizeF(8, 8)));
    }
    PaintCut(painter, chosen);
    for (const auto& guide : graphics_.guides) {
        const bool isMarked = guide.owner == selected_ || guide.owner == hovered_;
        painter.setPen(QPen(guide.owner == selected_ ? chosen : isMarked ? under : QColor(0x35, 0x9a, 0x59), isMarked ? 2.0 : 1.2, Qt::DashDotLine));
        painter.drawLine(ToScreen(guide.from), ToScreen(guide.to));
    }
    if ((tool_ == Tool::Magnet || tool_ == Tool::SymbolFrame) && !clicks_.empty()) {
        painter.setPen(QPen(chosen, 1.5, Qt::DashLine));
        const QPointF first = ToScreen(clicks_.front());
        tool_ == Tool::Magnet ? painter.drawLine(first, ToScreen(SnapSketch(cursor_))) : painter.drawRect(QRectF(first, ToScreen(cursor_)).normalized());
    }
}

void DrawingCanvas::Paint(QPainter& painter) {
    const Theme& theme = CurrentTheme();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.fillRect(rect(), theme.dark ? QColor(0x2b, 0x2f, 0x36) : byTouch_ ? QColor(0xe4, 0xe7, 0xeb)
                                                                              : QColor(0xb4, 0xbb, 0xc4));
    const QRectF paper(origin_, scale_ * QSizeF(graphics_.width, graphics_.height));
    painter.fillRect(paper.translated(3, 3), QColor(0, 0, 0, 60));
    // The paper is light in the dark theme too. On the desktop it is cream, as in Inventor. It prints white.
    painter.fillRect(paper, byTouch_ ? QColor(Qt::white) : QColor(0xfb, 0xfa, 0xee));

    // The colors have to be readable on white, whatever the theme is.
    const QColor chosen(0x0a, 0x6e, 0xd1);
    const QColor under(0x3d, 0x8f, 0xdd);
    const QColor lost(0xc4, 0x12, 0x9c);
    SheetLook look;
    look.lines = QColor(0x15, 0x17, 0x1a);
    look.annotation = QColor(0x24, 0x3f, 0x5f);
    look.thinnest = 1.0 / scale_;
    look.highlight = [&](int owner) {
        if (owner == 0) {
            return QColor();
        }
        if (owner == selected_) {
            return chosen;
        }
        if (owner == hovered_) {
            return under;
        }
        const bool isLost = std::find(graphics_.lost.begin(), graphics_.lost.end(), owner) != graphics_.lost.end();
        return isLost ? lost : QColor();
    };
    PaintSelection(painter, look, chosen, under, paper);

    const View* view = ToolView();
    if (tool_ == Tool::Section && view && !clicks_.empty() && !preview_) {
        QPolygonF line;
        for (const auto& p : clicks_) {
            line << ToScreen(drawing::ToSheet(*view, p));
        }
        if (GoesOnCutting(cursor_)) {
            line << ToScreen(drawing::ToSheet(*view, SnapCut(*view, cursor_)));
        }
        painter.setPen(QPen(chosen, 1.5, Qt::DashLine));
        painter.drawPolyline(line);
    }
    for (const auto& draft : CurrentSheet().views) {
        const auto geometry = draft.kind == ViewKind::Draft ? GeometryOf(draft) : nullptr;
        if (geometry && geometry->edges.empty()) { // Only on the screen, to show where to draw
            const QRectF place = QRectF(ToScreen(drawing::ToSheet(draft, geometry->low)), ToScreen(drawing::ToSheet(draft, geometry->high))).normalized();
            painter.setPen(QPen(QColor(0x5b, 0x64, 0x70), 1.0, Qt::DashLine));
            painter.drawRect(place);
            painter.drawText(place.adjusted(6, 6, -6, -6), static_cast<int>(Qt::AlignCenter) | static_cast<int>(Qt::TextWordWrap), tr("Draw here with Line, Rectangle, Circle or Arc."));
        }
    }
    PaintTool(view, painter, chosen, under);
    const auto showAnchor = [&](const View& on, const Anchor& anchor) {
        const auto geometry = GeometryOf(on);
        const auto place = drawing::Locate(*geometry, anchor);
        const auto* edge = geometry->Find(anchor.body, anchor.edge);
        if (!place || !edge) {
            return;
        }
        if (place->kind == drawing::AnchorPlace::Kind::Point) {
            painter.setPen(QPen(chosen, 2.0));
            painter.drawRect(QRectF(ToScreen(drawing::ToSheet(on, place->from)) - QPointF(5, 5), QSizeF(10, 10)));
            return;
        }
        QPolygonF line;
        for (const auto& p : edge->points) {
            line << ToScreen(drawing::ToSheet(on, p));
        }
        painter.setPen(QPen(chosen, 3.0));
        painter.drawPolyline(line);
    };
    if (view) {
        for (const auto& anchor : picked_) {
            showAnchor(*view, anchor);
        }
    }
    const View* hoverView = view ? view : ViewAt(cursor_);
    if (hoverView && hoveredAnchor_) {
        showAnchor(*hoverView, *hoveredAnchor_);
    }
    PaintPlacing(painter);
}

} // namespace spark3d::ui::desktop
