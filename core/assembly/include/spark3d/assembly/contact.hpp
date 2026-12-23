#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <memory>
#include <optional>

namespace spark3d::assembly {

/// The surface of a part as small triangles, to find out quickly whether it runs into another one.
class ContactSurface {
public:
    /// The shape in the coordinates of the part. Fails for a shape without faces.
    [[nodiscard]] static kernel::Result<std::shared_ptr<const ContactSurface>> Make(const kernel::Shape& shape);

    /// The shortest side of the box around it, in mm.
    [[nodiscard]] double Thickness() const;

    struct Data;
    explicit ContactSurface(std::unique_ptr<const Data> data);
    ~ContactSurface();
    ContactSurface(const ContactSurface&) = delete;
    ContactSurface& operator=(const ContactSurface&) = delete;

private:
    friend std::optional<kernel::Vec3> FindOverlap(const ContactSurface&, const kernel::Plane3&, const ContactSurface&,
                                                   const kernel::Plane3&);
    std::unique_ptr<const Data> data_;
};

/// Nothing while the two parts are apart or only touch, like a shaft in its hole or a block on a
/// table. Otherwise the normal, in the model, of the face that was hit.
[[nodiscard]] std::optional<kernel::Vec3> FindOverlap(const ContactSurface& a, const kernel::Plane3& placeA,
                                                      const ContactSurface& b, const kernel::Plane3& placeB);

} // namespace spark3d::assembly
