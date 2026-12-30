#pragma once

#include "spark3d/machining/job.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <QObject>
#include <QPointer>

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace spark3d::viewport {
class ViewportWidget;
}

namespace spark3d::ui::desktop {

/// Draws the block that a program cuts in place of the model, with the tool and its way. Afterwards the model and the
/// view are as they were before.
class MachiningView final : public QObject {
public:
    using Projection = std::function<viewport::CameraState(const viewport::CameraState&)>;

    /// The block looks like the body `bodyId`.
    MachiningView(viewport::ViewportWidget& view, std::string bodyId, machining::Frame frame, Projection inProjection);
    ~MachiningView() override;
    MachiningView(const MachiningView&) = delete;
    MachiningView& operator=(const MachiningView&) = delete;

    /// Everything in the coordinates of the program. Without a tool, only its tip is marked.
    void Show(const kernel::Triangles& block, const std::optional<machining::Tool>& tool, const kernel::Vec3& tip);
    void ShowPaths(const std::vector<std::vector<kernel::Vec3>>& done, const std::vector<std::vector<kernel::Vec3>>& ahead);
    /// A place where something is wrong, or nothing.
    void Mark(const std::optional<kernel::Vec3>& place);
    /// Looks at this box from the side of the tool, so that all of it is seen.
    void LookAt(const kernel::BoundingBox& box);

private:
    void DrawGuides();
    [[nodiscard]] std::vector<std::vector<kernel::Vec3>> InModel(const std::vector<std::vector<kernel::Vec3>>& lines) const;

    viewport::ViewportWidget& view_;
    QPointer<QObject> living_; // Null once the view is gone
    std::string bodyId_;
    machining::Frame frame_;
    Projection inProjection_;
    viewport::CameraState before_;
    viewport::Guides guides_;
};

} // namespace spark3d::ui::desktop
