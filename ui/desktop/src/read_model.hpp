#pragma once

#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"

#include <filesystem>

namespace spark3d::ui::desktop {

/// Reads a part or an assembly into an empty session, as if it had just been opened. Can run on any thread. Takes long for
/// large models. Returns what the file holds beside the features, or why it cannot be used.
/// With `released`, the folder of the files of a release, it takes parts only from there and refuses a model that does not work
/// with them. With `keepsFaults` it leaves out what does not work instead. Without `released` it can show the copies of parts that an assembly keeps, and leaves out what does not work.
[[nodiscard]] kernel::Result<document::DocumentState> ReadModel(const std::filesystem::path& file, document::DocumentSession& session,
                                                                const std::filesystem::path& released = {}, bool keepsFaults = false);

} // namespace spark3d::ui::desktop
