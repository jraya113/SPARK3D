#pragma once

#include "spark3d/viewport/viewport_types.hpp"

#include <QObject>
#include <QPoint>
#include <QPointF>

#include <optional>
#include <string>

class QTimer;
class QWidget;

namespace spark3d::ui::desktop {

class DesktopWorkspace;

/// The corners, middles and centers that a click for a constraint or a joint snaps to, and the dot that shows them.
class PointSnap final : public QObject {
    Q_OBJECT

public:
    /// Belongs to the workspace.
    explicit PointSnap(DesktopWorkspace& workspace);

    /// Shows the point near this place a moment after the mouse has stopped there.
    void WaitForSnap(const QPoint& at);
    void HideSnap();
    /// What a click on this item means now.
    [[nodiscard]] viewport::SelectionInfo Snapped(viewport::SelectionInfo item) const;

private:
    /// A corner, middle or center that a click for a constraint or a joint can mean.
    struct SnapPoint {
        std::string itemId; // See document::PointOnItem
        QPointF pixel;      // Where it is in the 3D view
    };
    /// The one nearest to a place in the view, on this face or edge. Only a near one unless `always`.
    [[nodiscard]] std::optional<SnapPoint> SnapAt(const QPointF& at, const viewport::SelectionInfo& item, bool always) const;
    [[nodiscard]] bool SnapsToPoints(bool& always) const;
    void ShowSnap();

    DesktopWorkspace& workspace_;
    QTimer* snapTimer_ = nullptr;
    QPoint snapPointer_;
    QWidget* snapMark_ = nullptr;
};

} // namespace spark3d::ui::desktop
