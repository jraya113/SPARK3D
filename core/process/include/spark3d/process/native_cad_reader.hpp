#pragma once

#include <chrono>
#include <filesystem>
#include <string>

namespace spark3d::process {

/// What cadmpeg makes of a file of SolidWorks or Inventor
struct NativeCadFiles {
    std::filesystem::path shape;   // The exact shape, as a STEP file
    std::filesystem::path history; // The steps that made it, as CADIR JSON. Empty when there are none
};

/// Reads a native file with the program `cadmpeg` and writes the results into `folder`. An empty
/// program path looks for `cadmpeg` on PATH. Returns an error message, or an empty string on success.
///
/// The program works on a copy with a plain name, and is stopped at the time limit. A history that
/// cannot be read is no error, because the shape is still good.
[[nodiscard]] std::string ReadNativeCad(const std::filesystem::path& program,
                                        const std::filesystem::path& input,
                                        const std::filesystem::path& folder,
                                        std::chrono::milliseconds timeLimit,
                                        NativeCadFiles& files);

} // namespace spark3d::process
