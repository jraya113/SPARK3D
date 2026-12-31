#pragma once

#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"

#include <filesystem>

namespace spark3d::ui::desktop {

/// Reads a part or an assembly into an empty session, as if it had just been opened. Can run on any thread. Takes long for
/// large models. Returns what the file holds beside the features, or why it cannot be used.
[[nodiscard]] kernel::Result<document::DocumentState> ReadModel(const std::filesystem::path& file, document::DocumentSession& session);

} // namespace spark3d::ui::desktop
