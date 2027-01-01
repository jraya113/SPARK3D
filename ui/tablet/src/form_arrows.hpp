#pragma once

#include "spark3d/viewport/camera_math.hpp"
#include "spark3d/viewport/handle.hpp"

#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QVariantList>

#include <vector>

namespace spark3d::viewport {
class ViewportWidget;
}

namespace spark3d::ui::tablet {

/// The arrows that a panel of the desktop's commands gives the shared viewport, for the touch interface, which draws them
/// itself. A dragged one tells the panel through ViewportWidget::HandleDragged, as the mouse does on the desktop.
///
/// Arrows that turn something are left out: no panel shows them on the tablet.
class FormArrows final : public QObject {
    Q_OBJECT
    /// Each with `visible`, `x`, `y` and `angle` in degrees on the screen, and the `name` of its value
    Q_PROPERTY(QVariantList list READ List NOTIFY Changed)
    Q_PROPERTY(int count READ Count NOTIFY Changed)

public:
    using QObject::QObject;

    void Attach(viewport::ViewportWidget* view);
    [[nodiscard]] QVariantList List() const;
    [[nodiscard]] int Count() const { return static_cast<int>(arrows_.size()); }

    Q_INVOKABLE void press(int index, double x, double y);
    Q_INVOKABLE void move(double x, double y);
    Q_INVOKABLE void release();

signals:
    void Changed();

private:
    void Show(const std::vector<viewport::Handle>& handles);
    /// How far the arrow goes on the screen for each mm. Zero when it points to the eye or away from it.
    [[nodiscard]] viewport::ScreenPoint PerMm(const viewport::Handle& arrow) const;
    void Tell(bool done);

    QPointer<viewport::ViewportWidget> view_;
    std::vector<viewport::Handle> arrows_;
    viewport::Handle held_; // As it was when the finger touched it. No ID when none is held.
    viewport::ScreenPoint scale_;
    QPointF from_;
    double value_ = 0.0;
};

} // namespace spark3d::ui::tablet
