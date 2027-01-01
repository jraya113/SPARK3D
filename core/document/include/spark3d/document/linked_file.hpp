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

/// Says which documents take their parts from the files as they are now, even if they keep copies of other versions, because
/// something else looks after the versions, such as a vault. A copy still stands for a file that is missing.
using FilesQuestion = std::function<bool(const std::filesystem::path& document)>;
/// Asked on any thread, so set it before documents are read. Without it, every document uses its copies.
void SetFilesQuestion(FilesQuestion question);
[[nodiscard]] bool TakesPartsFromFiles(const std::filesystem::path& document);

/// The file that `document` names as `file`, like ComponentFileName. When it is on another computer
/// and the user does not want that, it is the file of the same name beside the document.
/// Finds a file with an old ending also after it was renamed to a new one, see package::PresentFile.
[[nodiscard]] std::string LinkedFile(const std::filesystem::path& document, std::string_view file);

} // namespace spark3d::document
