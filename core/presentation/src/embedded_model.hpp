#pragma once

#include "spark3d/io/io_types.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <string>

namespace spark3d::presentation {

/// The model as a GLB file in base64, for a page that needs no other files.
/// Empty when the assembly has no faces.
[[nodiscard]] kernel::Result<std::string> EmbeddedModel(const io::AssemblyDocument& assembly, double linearDeflection);

} // namespace spark3d::presentation
