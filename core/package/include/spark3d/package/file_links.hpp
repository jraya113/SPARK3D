#pragma once

#include <filesystem>
#include <functional>
#include <string>

// The names that a saved file has for other files: the parts of an assembly, the model of a drawing or a presentation, the
// table of the parameters, and the picture behind a model. Whoever moves files can change them without opening a model.
namespace spark3d::package {

/// Gets the name of a file as it stands there, with "/" and without a place inside of that file, and gives the new one.
using NewLink = std::function<std::string(const std::string& link)>;

/// Changes the names of other files in all documents of a file. Standard parts and documents of the same file stay. A placed
/// part that is called after its file, such as "Shaft:1", gets the new name too, and a released document stays unchanged
/// since its release. In a work instruction, it changes the link to the model. Writes nothing when all names stay. Gives what went wrong, or nothing.
[[nodiscard]] std::string ChangeFileLinks(const std::filesystem::path& file, const NewLink& change);

/// Makes a copy of a file a new design: its documents have no part number, no revision, and were never released.
/// `isCopied` says which of the other files that it names are copies too. The copies of parts that the file holds of those
/// go, because they show the design that it was copied from. Gives what went wrong, or nothing.
[[nodiscard]] std::string MakeNewDesign(const std::filesystem::path& file, const std::function<bool(const std::string& link)>& isCopied);

} // namespace spark3d::package
