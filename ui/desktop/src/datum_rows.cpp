#include "datum_rows.hpp"

#include "browser_rows.hpp"
#include "sketch_canvas.hpp"

#include <QEvent>
#include <QMouseEvent>
#include <QTreeWidget>

namespace spark3d::ui::desktop {

DatumRows::DatumRows(SketchCanvas& canvas, QTreeWidget& browser) : QObject(&canvas), canvas_(canvas), browser_(browser) {
    browser.installEventFilter(this);
    browser.viewport()->installEventFilter(this);
    connect(&canvas, &SketchCanvas::ToolChanged, this, [this]() {
        if (canvas_.isVisible()) { // Otherwise no sketch is open, and the browser is on.
            browser_.setEnabled(IsRunning());
        }
    });
}

bool DatumRows::IsRunning() const {
    return canvas_.isVisible() && canvas_.CurrentTool() == SketchCanvas::Tool::Project;
}

void DatumRows::Press(QTreeWidgetItem& row, const QPoint& at) {
    const QString datum = row.data(0, kRolePartDatum).toString() + row.data(0, kRoleDatum).toString();
    const bool isBeside = at.x() < browser_.visualItemRect(&row).left(); // On the arrow
    if (!isBeside && !datum.isEmpty()) {
        canvas_.TakeDatum(datum.toStdString());
    } else if (row.childCount() > 0) {
        row.setExpanded(!row.isExpanded());
    }
}

bool DatumRows::eventFilter(QObject* watched, QEvent* event) {
    if (!IsRunning()) {
        return false;
    }
    switch (event->type()) {
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick:
        if (const auto* mouse = static_cast<QMouseEvent*>(event); watched == browser_.viewport() && mouse->button() == Qt::LeftButton) {
            const QPoint at = mouse->position().toPoint();
            if (auto* row = browser_.itemAt(at)) {
                Press(*row, at);
            }
        }
        canvas_.setFocus(); // For Esc
        return true;
    case QEvent::MouseButtonRelease:
    case QEvent::MouseMove:
    case QEvent::ContextMenu:
    case QEvent::KeyPress: return true;
    default: return false;
    }
}

} // namespace spark3d::ui::desktop
