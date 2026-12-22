#pragma once

#include "spark3d/drawing/model_annotations.hpp"
#include "spark3d/mbd/part_features.hpp"

#include <optional>
#include <string>
#include <vector>

namespace spark3d::mbd {

/// The pieces of a weld along a joint, in mm.
struct WeldPieces {
    double each = 0.0;  // 0: one piece as long as the joint
    double pitch = 0.0; // From the middle of a piece to the middle of the next. 0 with one piece
    int count = 0;      // 0: as many as fit
    bool operator==(const WeldPieces&) const = default;
};
/// Reads "30", "30-60" (30 long, one every 60) and "3x30 (60)" (three pieces with gaps of 60). An empty
/// text is the whole joint. Nothing when the text says something else.
[[nodiscard]] std::optional<WeldPieces> PiecesOf(const std::string& text);

/// The legs of a fillet weld from its size, such as "6", "z6", "6x8" or "a4". An "a" is the thickness
/// from the root to the face, which gives the legs together with the angle between the faces in radians.
struct Legs {
    double first = 0.0;
    double second = 0.0;
};
[[nodiscard]] std::optional<Legs> LegsOf(const std::string& size, double angle);
/// The area of the cross-section of a groove weld without the part that stands proud. Nothing for kinds
/// whose shape the symbol does not say, or without a depth.
[[nodiscard]] std::optional<double> GrooveArea(const drawing::WeldSign& sign);

/// Works out the weld between two faces that a weld symbol is about: where the faces meet, how long the
/// weld is, and for a fillet the solid. The other side is that of the same wall. With "all around", every
/// wall of the same body that meets the larger face is welded. Beads end at corners, without a miter.
[[nodiscard]] drawing::ModelWeld WeldOf(const drawing::Weld& weld, const std::vector<Reference>& on, const PartFeatures& part);

} // namespace spark3d::mbd
