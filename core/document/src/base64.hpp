#pragma once

#include <optional>
#include <string>
#include <string_view>

/// Bytes as text, for files inside a document (private to core/document).
namespace spark3d::document {

[[nodiscard]] std::string EncodeBase64(std::string_view bytes);
/// Nothing when the text is damaged.
[[nodiscard]] std::optional<std::string> DecodeBase64(std::string_view text);

} // namespace spark3d::document
