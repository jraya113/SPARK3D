#pragma once

#include "spark3d/document/datums.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <vtkSmartPointer.h>

#include <optional>
#include <string>
#include <utility>
#include <vector>

class vtkActor;
class vtkRenderer;
class vtkTextActor;

namespace spark3d::viewport {

/// Draws the planes, axes and points that a model is built on, all of them around the origin.
class DatumLayer {
public:
    explicit DatumLayer(vtkRenderer* renderer);
    ~DatumLayer();
    DatumLayer(const DatumLayer&) = delete;
    DatumLayer& operator=(const DatumLayer&) = delete;

    void Set(const std::vector<document::Datum>& datums);
    /// The one that is about to be made. It can't be picked.
    void SetPreview(std::optional<document::Datum> datum);
    /// The box that they fill, in mm.
    void SetReach(const kernel::Vec3& low, const kernel::Vec3& high);
    /// Shows every plane, also the hidden ones, because the user is asked for one.
    void SetChoosing(bool on);
    void SetVisible(bool on);
    /// False leaves out the planes, axes and center of the origin, but not the work planes.
    void SetOriginVisible(bool on);
    /// Leaves whole kinds of them out, except the selected one and those to choose from.
    void SetKinds(const ObjectVisibility& kinds);
    void SetInks(const SceneInks& inks);
    void Select(const std::string& id);
    bool SetHover(const std::string& id);
    [[nodiscard]] const std::string& Selected() const noexcept { return selected_; }
    [[nodiscard]] bool Has(const std::string& id) const;
    [[nodiscard]] bool IsDrawn(const std::string& id) const;

    struct Hit {
        std::string id;     // Empty for none
        double depth = 0.0; // From the eye, along the direction that the camera looks in
        bool onLine = false; // On an axis, a point or the border of a plane, not inside the plane
    };
    /// What is within `radius` of a point in framebuffer pixels, lines first. While the user is asked
    /// for a plane, only planes.
    [[nodiscard]] Hit Pick(double x, double y, double radius) const;

    /// They are drawn as large as the model, so framing the model must not count them. False leaves
    /// them out.
    void SetCounted(bool on);

private:
    struct Item {
        document::Datum datum;
        std::vector<std::pair<kernel::Vec3, kernel::Vec3>> lines; // Two equal ends for a point
        vtkSmartPointer<vtkActor> border;
        vtkSmartPointer<vtkActor> fill; // Null unless it is a plane
        vtkSmartPointer<vtkTextActor> label; // Null for a point
    };
    void Build();
    void Clear();
    void Color();
    [[nodiscard]] bool Draws(const Item& item) const;
    /// Where the box starts and ends along a line from `origin`, in mm.
    [[nodiscard]] std::pair<double, double> SpanAlong(const kernel::Vec3& origin, const kernel::Vec3& way) const;

    vtkRenderer* renderer_;
    std::vector<document::Datum> datums_;
    std::optional<document::Datum> preview_;
    std::vector<Item> items_;
    kernel::Vec3 low_{-50.0, -50.0, -50.0};
    kernel::Vec3 high_{50.0, 50.0, 50.0};
    bool choosing_ = false;
    bool visible_ = true;
    bool originVisible_ = true;
    ObjectVisibility kinds_;
    SceneInks inks_;
    std::string selected_;
    std::string hover_;
};

} // namespace spark3d::viewport
