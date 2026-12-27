#pragma once

#include "spark3d/services/pdm/vault_types.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace spark3d::services::pdm {

/// The folder of the vault that holds the files of all branches.
inline constexpr const char* kBranchFolder = "Branches";

/// What became of a branch. The values are saved.
enum class BranchState { Open = 0, TakenOver = 1, Dropped = 2 };

/// A change that is tried out beside the main version. Its files lie in a folder of their own, below which they have the
/// same places as the files that they came from, so that assemblies find their parts there.
struct Branch {
    Id id = 0;
    std::string name;
    std::string author;
    std::int64_t created = 0;
    std::int64_t closed = 0; // 0 while it is open
    BranchState state = BranchState::Open;
    Id folder = 0;
    int files = 0;
};

/// How a file of a branch differs from the main version.
enum class BranchChange {
    Same,    // Taking the branch over leaves the main file alone
    Changed, // The main file gets a new version
    New,     // The file was added in the branch
    Both,    // The main file has changed as well, so someone has to choose
    Lost     // The branch changed it, and the main file was deleted
};

struct BranchFile {
    Id file = 0;   // In the branch
    Id origin = 0; // 0 for a new one
    std::string path; // Of the main file, or where a new one goes
    BranchChange change = BranchChange::Same;
    int version = 0;     // In the branch
    int baseVersion = 0; // Of the main file when the branch began
    int mainVersion = 0; // Of the main file now
    std::string checkedOutBy;
};

/// What to do with the files that changed on both sides, or whose main file was deleted.
struct BranchChoice {
    std::vector<Id> take;  // The file of the branch becomes the newest version
    std::vector<Id> leave; // The main file stays as it is
};

} // namespace spark3d::services::pdm
