#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <functional>

class QMouseEvent;
class QPoint;

namespace spark3d::viewport {
class ViewportWidget;
}

namespace spark3d::ui::desktop {

/// A part that hangs on the pointer, as in Autodesk Inventor: every click puts one down, until Esc, Enter
/// or OK in the right-click menu.
class PlaceTool final : public QObject {
    Q_OBJECT

public:
    /// Puts the part down there. `grounded` when the user asked for the origin. False ends the tool.
    using Drop = std::function<bool(const kernel::Plane3& place, bool grounded)>;

    explicit PlaceTool(QObject* parent) : QObject(parent) {}

    /// Ends what is running. Null while the 3D view is somewhere else.
    void SetViewport(viewport::ViewportWidget* viewport);
    void Start(const kernel::Shape& shape, const kernel::BoundingBox& bounds, const QString& name, Drop drop);
    /// The versions that the part has. The menu offers them, and `choose` starts the tool with another one.
    void OfferVersions(const QStringList& versions, const QString& current, std::function<void(const QString&)> choose);
    [[nodiscard]] bool IsRunning() const noexcept { return drop_ != nullptr; }
    /// Takes the part off the pointer. Those that were put down stay.
    void Finish();

    /// True when the tool has used the event of the 3D view.
    bool OnMouse(const QMouseEvent& event);
    void ShowMenu(const QPoint& at);
    /// Turns the part by a quarter around X, Y or Z of the assembly, for 0 to 2.
    void Turn(int axis);
    void PlaceAtOrigin();

signals:
    void Message(const QString& text);

private:
    [[nodiscard]] kernel::Plane3 Place() const;
    void Put(const kernel::Plane3& place, bool grounded);

    QPointer<viewport::ViewportWidget> viewport_;
    Drop drop_;
    QString name_;
    QStringList versions_;
    QString version_;
    std::function<void(const QString&)> chooseVersion_;
    kernel::Vec3 held_{};   // The point of the part that is under the pointer, in the part
    kernel::Vec3 depth_{};  // The part hangs as far from the eye as this
    kernel::Vec3 normal_{0.0, 0.0, 1.0};
    kernel::Vec3 xDir_{1.0, 0.0, 0.0};
    QPointF pointer_;
    QPointF pressed_;
    bool isPressed_ = false;
};

} // namespace spark3d::ui::desktop
