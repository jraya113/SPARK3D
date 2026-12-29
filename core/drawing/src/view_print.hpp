#pragma once

#include "spark3d/drawing/view_geometry.hpp"

#include <TopoDS_Shape.hxx>

#include <optional>
#include <string>

namespace spark3d::drawing::detail {

/// Takes in everything that a view is made from. The same values always give the same name.
class ViewPrint {
public:
    ViewPrint();

    void Add(double value);
    void Add(const std::string& text);
    void Add(const Vec2& v);
    void Add(const Vec3& v);
    void Add(const Frame& frame);
    /// The place of the shape only. See ContentOf for the rest.
    void AddPlace(const TopoDS_Shape& shape);

    /// A checksum, as the name of a file
    [[nodiscard]] std::string Name() const;

private:
    std::string all_;
};

/// Stands for the shape without its place and its triangles. A view writes to the shape, so ask before the first one.
[[nodiscard]] std::string ContentOf(const TopoDS_Shape& shape);

[[nodiscard]] bool AreViewsKept();
/// Nothing when it was not kept, or when its file is damaged.
[[nodiscard]] std::optional<ViewGeometry> ReadView(const std::string& name);
/// Only for a view as Compute makes it, without the sizes of the model. A view that cannot be kept is no fault.
void KeepView(const std::string& name, const ViewGeometry& view);
/// For CountViews
void CountComputed();

} // namespace spark3d::drawing::detail
