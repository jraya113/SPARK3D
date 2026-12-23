#pragma once

#include "spark3d/document/component.hpp"
#include "spark3d/document/document_state.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <memory>
#include <string>
#include <vector>

// Parts that are made from the bodies of one document and keep following it, as when a whole product is laid
// out in one part first. Zero Qt dependencies.
namespace spark3d::document {

/// What a new part takes from its source. The IDs and names are those of ComponentPart.
struct LinkedPart {
    std::vector<std::string> bodyIds{};
    std::vector<std::string> sketchIds{};
    std::vector<std::string> parameters{};
};

/// A document whose bodies, sketches and parameters come from `source` and change with it.
[[nodiscard]] kernel::Result<DocumentState> MakeLinkedPart(const std::shared_ptr<const ComponentPart>& source, const LinkedPart& wanted,
                                                           LengthUnit unit);

/// An assembly with each part where it is in the source. Nothing moves them.
[[nodiscard]] kernel::Result<DocumentState> AssembleInPlace(const std::vector<std::shared_ptr<const ComponentPart>>& parts, LengthUnit unit);

} // namespace spark3d::document
