#pragma once

#include "spark3d/package/package.hpp"

#include <optional>
#include <string>
#include <vector>

// What a work instruction from Instructor says, to show it without that program.
namespace spark3d::package {

struct InstructionStep {
    std::string title;
    std::string text;
    std::vector<std::string> shapes;  // Entries of the file with the parts that this step adds, in the BREP format
    std::vector<std::string> needs;   // Fasteners and tools, such as "4 x Hex head screw M6 x 16, 9 Nm"
    struct Note {
        std::string kind; // "info", "caution", "warning" or "check"
        std::string text;
    };
    std::vector<Note> notes;
    std::string picture; // The entry of the first picture, or empty
    std::string drawing; // The same for a PDF file
    int drawingPage = 1;
};

struct InstructionSteps {
    std::string title;
    std::vector<std::string> shapes; // Of the whole model. Each part is in its place.
    std::vector<InstructionStep> steps;
};

/// Nothing, with the reason in `problem`, when this is no instruction or when a newer program made it.
[[nodiscard]] std::optional<InstructionSteps> ReadInstructionSteps(const Reader& file, std::string& problem);

} // namespace spark3d::package
