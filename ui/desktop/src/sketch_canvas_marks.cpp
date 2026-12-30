// What a check of the sketch points out, over the drawing
#include "sketch_canvas.hpp"

#include "theme.hpp"

#include <QPainter>

#include <algorithm>
#include <utility>

namespace spark3d::ui::desktop {

void SketchCanvas::SetMarks(SketchMarks marks) {
    marks_ = std::move(marks);
    update();
}

void SketchCanvas::DrawMarks(QPainter& painter) const {
    const auto& drawn = editor_.Data();
    const QColor red = CurrentTheme().error;
    painter.setBrush(Qt::NoBrush);
    for (const int id : marks_.curves) {
        const auto* curve = document::FindCurve(drawn, id);
        if (!curve) {
            continue; // Gone since the check
        }
        painter.setPen(QPen(red, 3.0));
        if (sketch::SketchEditor::IsAxisLine(*curve)) {
            painter.drawPath(PathThrough(WholeAxis(*curve)));
        } else {
            DrawCurve(painter, document::GeometryOf(drawn, *curve));
        }
    }
    painter.setPen(QPen(red, 2.5));
    for (const int id : marks_.points) {
        if (const auto* point = document::FindPoint(drawn, id)) {
            painter.drawEllipse(ToScreen(point->at), 6.0, 6.0);
        }
    }
    for (const auto& at : marks_.rings) {
        painter.drawEllipse(ToScreen(at), 9.0, 9.0);
    }
    if (marks_.chosen) {
        painter.setPen(QPen(red, 3.5));
        painter.drawEllipse(ToScreen(*marks_.chosen), 15.0, 15.0);
    }
    for (const auto& label : Labels()) {
        if (std::find(marks_.constraints.begin(), marks_.constraints.end(), label.constraint) != marks_.constraints.end()) {
            painter.setPen(QPen(red, 2.5));
            painter.drawRoundedRect(label.box.adjusted(-2.0, -2.0, 2.0, 2.0), 4.0, 4.0);
        }
    }
}

} // namespace spark3d::ui::desktop
