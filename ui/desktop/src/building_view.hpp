#pragma once

#include "spark3d/bim/plan_snap.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QString>

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace spark3d::viewport {
class ViewportWidget;
}

namespace spark3d::ui::desktop {

/// Lets the user drag the selected parts of a building in the 3D view, and the ends of a wall, a beam, a duct or a pipe.
class BuildingDrag final : public QObject {
public:
    struct Host {
        std::function<const bim::IfcDocument*()> building; // Null when nothing can be dragged now
        std::function<std::vector<std::string>()> selected; // Only parts that are in the picture
        std::function<document::LengthUnit()> unit;
        std::function<void(bim::IfcDocument, const QString&)> store; // With what to tell the user
        std::function<void(const QString&)> tell;
    };
    BuildingDrag(Host host, QObject* parent) : QObject(parent), host_(std::move(host)) {}

    void SetView(viewport::ViewportWidget* view);
    /// Marks the ends that can be dragged. Call it after another selection or another building.
    void ShowEnds();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    /// What the mouse holds
    struct Grip {
        std::optional<std::size_t> end; // Of the only selected part
        bim::Vec3 at{};                 // The place that is moved to where a snap is
        bim::Vec3 pressed{};            // In the plan at the same height
        QPointF pixel;
    };
    struct Target {
        bim::Vec3 by{};
        std::vector<bim::FlatLine> helpers;
    };
    [[nodiscard]] std::vector<bim::Vec3> EndsOf(const bim::IfcDocument& building) const;
    [[nodiscard]] std::optional<Grip> GripAt(const QPointF& at) const;
    [[nodiscard]] std::optional<Target> TargetAt(const QPointF& at) const;
    void Show(const Target& target) const;
    void Drop(const Target& target);

    Host host_;
    QPointer<viewport::ViewportWidget> view_;
    std::optional<Grip> grip_;
    std::optional<bim::PlanSnap> snap_; // While dragging
    bool hasGuides_ = false;
};

/// The plan of a level in the 3D view: seen straight from above, and cut open above the doors
class BuildingPlan {
public:
    /// Shows the plan, or the view from before when it shows this plan already. True when the plan is shown now.
    bool Toggle(viewport::ViewportWidget& view, double height);
    [[nodiscard]] bool IsShown(const viewport::ViewportWidget& view) const;

private:

    std::optional<double> height_; // Of the cut in mm
    viewport::CameraState camera_; // From before
    std::optional<kernel::Plane3> section_;
};

} // namespace spark3d::ui::desktop
