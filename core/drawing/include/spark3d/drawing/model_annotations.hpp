#pragma once

#include "spark3d/drawing/drawing.hpp"

#include <string>
#include <variant>
#include <vector>

namespace spark3d::drawing {

/// What a size on the model goes from or to.
struct ModelPlace {
    enum class Kind { Plane, // `direction` is its normal
                      Line,  // Along `direction`: a straight edge, or the axis of a round face with `radius`
                      Point };
    Kind kind = Kind::Plane;
    Vec3 point{};
    Vec3 direction{0.0, 0.0, 1.0};
    double radius = 0.0;
    std::vector<Vec3> outline; // Points of the face or edge, which say how far it reaches
};

/// A size on the model. The kind, prefix, suffix and tolerance are in `text`, and its anchors are empty.
struct ModelSize {
    Dimension text;
    double value = 0.0;
    std::vector<ModelPlace> places; // One for a radius or a diameter, otherwise two
};

/// Something written on the model. It lies in a plane of its own, and everything about it is drawn there.
struct ModelAnnotation {
    int id = 0;
    Frame frame{};            // Of its plane. Texts read along `right`
    Vec3 tip{};               // Where the arrow points
    Vec3 at{};                // Where the text or sign is
    double textHeight = 3.5;  // In mm of the model
    std::variant<ModelSize, Sign, std::string> content; // A string is a note
};

} // namespace spark3d::drawing
