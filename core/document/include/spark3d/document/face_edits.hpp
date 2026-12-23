#pragma once

#include "spark3d/document/command_session.hpp"

#include <vector>

namespace spark3d::document {

/// What an EditFaces feature does with its faces. Stored as `kKind`, so append only.
enum class FaceEdit {
    Offset,   // By `kOffset`, towards the outside
    Move,     // By `kDx`, `kDy` and `kDz`
    Turn,     // By `kAngleDeg` around an axis, which is given as for a circular pattern
    Diameter, // Round faces get the diameter `kDiameter`. Fillets are made again with it
    Align,    // The first face goes to the plane or the axis of toolFaceId, and the others go along
    Copy,     // `kCount` copies of a hole, a pocket or a boss, each `kDx`, `kDy` and `kDz` further on
};

/// The faces that an EditFaces feature changes: the chosen ones first, and then those that belong to them by
/// the relations it keeps. Their indices in the body as it is now.
[[nodiscard]] kernel::Result<std::vector<int>> FacesOfEdit(const ICommandSession& session, const FeatureNode& edit);

} // namespace spark3d::document
