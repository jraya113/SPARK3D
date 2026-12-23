#pragma once

#include "spark3d/document/command_session.hpp"

#include <string>
#include <vector>

namespace spark3d::document {

/// Where one Finish of the model lies now.
struct FinishedFaces {
    std::string featureId;
    std::string name;
    std::string text; // What the user wrote about it
    FinishKind kind = FinishKind::Paint;
    double thickness = 0.0; // In mm. 0 when it is not known
    int color = 0;          // 0xRRGGBB
    std::string bodyId;
    std::vector<int> faces; // By index in the body
    double area = 0.0;      // In mm²
};

/// The finishes of the model in the order of its history. A later one wins where two share a face.
/// They follow their faces when those are divided.
[[nodiscard]] std::vector<FinishedFaces> FinishesOf(const ICommandSession& session);

/// Such as "Anodizing". In English, like the names of features.
[[nodiscard]] const char* NameOfFinish(FinishKind kind);
/// A color that suits the kind.
[[nodiscard]] int UsualColor(FinishKind kind);

} // namespace spark3d::document
