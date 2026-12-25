#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

namespace spark3d::document {

/// Asks the user whether files may be read from this computer in the network.
using ServerQuestion = std::function<bool(const std::string& server)>;

/// Who is asked when a document uses files on another computer than its own. Until this is set, and
/// after it is set to nothing, the answer is no.
void SetServerQuestion(ServerQuestion question);

/// The file that `document` names as `file`, like ComponentFileName. When it is on another computer
/// and the user does not want that, it is the file of the same name beside the document.
/// Finds a file with an old ending also after it was renamed to a new one, see package::PresentFile.
[[nodiscard]] std::string LinkedFile(const std::filesystem::path& document, std::string_view file);

} // namespace spark3d::document
