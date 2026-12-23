#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <array>
#include <optional>
#include <string>
#include <string_view>

namespace spark3d::recognition {

/// A short description of a shape that stays the same when the shape is moved, turned or mirrored.
/// Two of them can be compared without the shapes.
struct ShapeSignature {
    double volume = 0.0; // In mm^3. 0 for surfaces
    double area = 0.0;   // In mm^2
    std::array<double, 3> spread{};  // How the surface lies around its center, smallest first. The sum is 1
    std::array<double, 6> kinds{};   // Parts of the area: flat, cylinder, cone, sphere, torus, other. The sum is 1
    std::array<double, 32> distances{}; // How often two points of the surface are how far apart. The sum is 1

    bool operator==(const ShapeSignature&) const = default;
};

/// The same shape always gives the same description. Fails when the shape has no faces.
[[nodiscard]] kernel::Result<ShapeSignature> DescribeShape(const kernel::Shape& shape);

/// From 0 to 1, where 1 means the same form. The size makes no difference, see SizeRatio.
[[nodiscard]] double Similarity(const ShapeSignature& a, const ShapeSignature& b);
/// How many times as long `b` is as `a`, when both have the same form.
[[nodiscard]] double SizeRatio(const ShapeSignature& a, const ShapeSignature& b);

/// As one line of text, to keep beside a file.
[[nodiscard]] std::string ToText(const ShapeSignature& signature);
/// Nothing for a text that is something else, or that another version described in another way.
[[nodiscard]] std::optional<ShapeSignature> SignatureFrom(std::string_view text);

} // namespace spark3d::recognition
