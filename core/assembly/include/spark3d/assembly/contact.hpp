#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <memory>
#include <optional>
#include <vector>

namespace spark3d::assembly {

/// Where two surfaces are nearest to each other.
struct SurfaceGap {
    double distance = 0.0; // 0 when the surfaces meet
    kernel::Vec3 atA{};    // In the model
    kernel::Vec3 atB{};
};

/// The surface of a part as small triangles, to find out quickly whether it runs into another one.
class ContactSurface {
public:
    /// The shape in the coordinates of the part. Fails for a shape without faces.
    [[nodiscard]] static kernel::Result<std::shared_ptr<const ContactSurface>> Make(const kernel::Shape& shape);

    /// The shortest side of the box around it, in mm.
    [[nodiscard]] double Thickness() const;
    /// The box around it, in the coordinates of the part.
    [[nodiscard]] kernel::BoundingBox Bounds() const;
    /// How far the triangles can be from the real surface.
    [[nodiscard]] double Deviation() const;
    /// Where its largest faces look, without repeating a direction or its opposite.
    [[nodiscard]] std::vector<kernel::Vec3> Directions() const;

    struct Data;
    explicit ContactSurface(std::unique_ptr<const Data> data);
    ~ContactSurface();
    ContactSurface(const ContactSurface&) = delete;
    ContactSurface& operator=(const ContactSurface&) = delete;

private:
    friend std::optional<kernel::Vec3> FindOverlap(const ContactSurface&, const kernel::Plane3&, const ContactSurface&,
                                                   const kernel::Plane3&);
    friend std::optional<SurfaceGap> FindGap(const ContactSurface&, const kernel::Plane3&, const ContactSurface&,
                                             const kernel::Plane3&, double);
    std::unique_ptr<const Data> data_;
};

/// Nothing while the two parts are apart or only touch, like a shaft in its hole or a block on a
/// table. Otherwise the normal, in the model, of the face that was hit.
[[nodiscard]] std::optional<kernel::Vec3> FindOverlap(const ContactSurface& a, const kernel::Plane3& placeA,
                                                      const ContactSurface& b, const kernel::Plane3& placeB);

/// The gap between two surfaces, as far as it is not wider than `limit`. A part inside of another one, which
/// touches it nowhere, has a gap too.
[[nodiscard]] std::optional<SurfaceGap> FindGap(const ContactSurface& a, const kernel::Plane3& placeA, const ContactSurface& b,
                                                const kernel::Plane3& placeB, double limit);

} // namespace spark3d::assembly
