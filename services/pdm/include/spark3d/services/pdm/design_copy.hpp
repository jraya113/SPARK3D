#pragma once

#include "spark3d/services/pdm/vault_types.hpp"

#include <functional>
#include <string>
#include <vector>

// Copies a whole design: an assembly with its parts and drawings becomes a new one, which has nothing to do with the old one
// any more. Files that both should use stay as they are.
namespace spark3d::services::pdm {

class VaultClient;
class Workspace;

/// A file of a design, with what the user wants of it.
struct DesignFile {
    FetchItem file;
    std::string type;     // See kTypeProperty. Empty for files of other programs
    std::vector<Id> uses; // Of the other files of the design
    // Not from the vault:
    bool isCopied = true; // Otherwise the copy uses the same file.
    std::string path{};   // Of the copy
};
using Design = std::vector<DesignFile>;

/// How the copies are called.
struct CopyNames {
    std::string folder;  // For the copies, with "/" between folders
    std::string find;    // In the names of the files. Capital and small letters are the same
    std::string replace; // For what was found
};
/// Gives each file of the design its new path. What lies beside the first file or below goes to the same place in the new
/// folder, and all others right into it. No two copies get the same path.
void NameCopies(Design& design, const CopyNames& names);
/// Turns the copying of one file on or off. A copied part needs copies of all assemblies above it, because the old ones would
/// not use it. Without its assembly, a part and its drawings are not copied either.
void ChooseCopy(Design& design, Id file, bool isCopied);

/// Makes the copies and puts them into the vault as new files in work, with part numbers of their own when the vault gives
/// numbers. Also brings them to this computer. Gives their paths, in the order of the design.
std::vector<std::string> CopyDesign(VaultClient& client, Workspace& files, const Design& design, const std::string& comment,
                                    const std::function<void(const std::string& file, int number, int count)>& progress = {});

} // namespace spark3d::services::pdm
