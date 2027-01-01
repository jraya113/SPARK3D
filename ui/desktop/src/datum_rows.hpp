#pragma once

#include <QObject>

class QTreeWidget;
class QTreeWidgetItem;

namespace spark3d::ui::desktop {

class SketchCanvas;

/// The model browser is switched off while a sketch is open. While Project Geometry runs, this class switches
/// it on and hands the planes, axes and points that the user clicks there to the sketch. Everything else that
/// a click or a key does in the browser stays off. A child of the canvas.
class DatumRows final : public QObject {
    Q_OBJECT

public:
    DatumRows(SketchCanvas& canvas, QTreeWidget& browser);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    [[nodiscard]] bool IsRunning() const;
    void Press(QTreeWidgetItem& row, const QPoint& at);

    SketchCanvas& canvas_;
    QTreeWidget& browser_;
};

} // namespace spark3d::ui::desktop
