#pragma once

#include <cstdint>
#include <string>
#include <vector>

/// PDF, DXF and STEP files that belong to a released version. The program of whoever releases a file makes them, because the
/// server knows nothing about shapes. They are no files of the vault on their own and never change.
namespace spark3d::services::pdm {

struct ReleaseFile {
    std::string name;
    std::string content; // SHA-256
    std::int64_t size = 0;
};

/// What was made for one version of a file.
struct ReleaseSet {
    int version = 0;
    std::string revision;
    std::int64_t time = 0;
    std::string author;
    std::string problem; // What could not be made, and why
    std::vector<ReleaseFile> files;
};

/// A version that was released and waits for its files.
struct DueRelease {
    std::int64_t file = 0;
    std::string path;
    int version = 0;
    std::string revision;
};

} // namespace spark3d::services::pdm
