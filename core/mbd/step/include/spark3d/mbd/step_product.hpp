#pragma once

#include "spark3d/io/io_types.hpp"
#include "spark3d/mbd/annotations.hpp"

#include <string>
#include <vector>

namespace spark3d::mbd {

/// Puts what the document says about itself into a file, for each of its parts. `bodies` are those of its parts.
void AddProductToFile(const document::ICommandSession& session, const AnnotationSet& set, const std::vector<std::string>& bodies, io::AssemblyDocument& file);

/// Whether a file says more than shapes, looks, and materials: annotations, views, or data about its part.
[[nodiscard]] bool HasDefinition(const io::AssemblyDocument& file);

/// Takes what a file says about its only part into a document that says nothing about itself yet. The general notes go into
/// `set`. False when nothing has changed.
bool TakeProductFromFile(const io::AssemblyDocument& file, document::ICommandSession& session, AnnotationSet& set);

} // namespace spark3d::mbd
