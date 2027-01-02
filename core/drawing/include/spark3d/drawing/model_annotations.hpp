#pragma once

#include "spark3d/drawing/drawing.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <optional>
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
    double sweep = 0.0;        // Of an arc whose middle is the only point of the outline, in radians. 0 is all around
};

/// A size on the model. The kind, prefix, suffix and tolerance are in `text`, and its anchors are empty.
struct ModelSize {
    Dimension text;
    double value = 0.0;
    std::vector<ModelPlace> places; // One for a radius or a diameter, otherwise two
};

/// A size that the model is made with: a dimension of a sketch, or a length or radius of a feature.
struct ModelDimension {
    std::string id;      // The same for as long as the model has it
    std::string feature; // The name of the sketch or feature
    ModelSize size;
    Vec3 middle{}; // Of what it measures
    Vec3 at{};     // Where its text is on the model, seen from there
    Frame frame{}; // A level or upright size runs along one of these two directions
    bool flat = true; // Only a view that looks straight at the frame can show it
};

/// The weld itself, where a weld symbol says between which faces it is.
struct ModelWeld {
    std::vector<kernel::Shape> beads; // The solids of fillet welds
    double length = 0.0;              // Of all pieces on both sides, in mm
    double volume = 0.0;              // In mm3. 0 when the symbol does not say enough
    std::optional<Vec3> middle;       // Of the joint
    std::string problem;              // Why there is no weld, or no volume
    std::string body{};               // Of the model, when the weld is one of its bodies. Then `beads` is empty
};

/// Something written on the model. It lies in a plane of its own, and everything about it is drawn there.
struct ModelAnnotation {
    int id = 0;
    Frame frame{};            // Of its plane. Texts read along `right`
    Vec3 tip{};               // Where the arrow points
    Vec3 at{};                // Where the text or sign is
    double textHeight = 3.5;  // In mm of the model
    std::variant<ModelSize, Sign, std::string> content; // A string is a note
    std::optional<ModelWeld> weld{};
    std::string count{}; // Above the frame of a geometric tolerance, such as "4X"
    double unit = 1.0; // Millimeters in the unit of a geometric tolerance
    DimensionStandard standard = DimensionStandard::Asme;
    bool isListedOnly = false; // A weld without a symbol. It is in the weld table and nowhere else
};

/// The same plane with its directions turned around, so that a text along `right` is neither mirrored nor
/// upside down for someone who looks from the side of `eye` with `up` on top. Close to the limit it
/// stays as it was `before`, so that a text does not flicker while the view turns.
[[nodiscard]] Frame ReadableFrame(const Frame& frame, const Vec3& eye, const Vec3& up, const Frame& before);

} // namespace spark3d::drawing
