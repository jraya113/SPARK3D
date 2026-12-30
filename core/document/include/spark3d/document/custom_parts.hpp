#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/materials/material_library.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::document {

struct DocumentState;

/// A part that the user added to the Content Center, for example one that is made with a special process.
struct CustomPart {
    std::string file{};     // Its name in the folder. Given by the folder
    std::string name{};     // Unique in the folder
    std::string process{};  // How it is made, such as "Sheet metal". Any words
    std::string number{};   // Part number
    std::string supplier{};
    std::string notes{};
    std::string material{}; // The name of the material in the file. Given by the folder

    bool operator==(const CustomPart&) const = default;
};

/// What is wrong with the texts of the part, in English, or nothing.
[[nodiscard]] std::string ProblemWith(const CustomPart& part);

/// A folder with the files of such parts and a list of them. Several people can use the same one. Every call reads the
/// list again, and one that cannot be read is never written over.
class CustomPartFolder {
public:
    explicit CustomPartFolder(std::filesystem::path folder)
        : folder_(std::move(folder)) {}

    /// By process and name. Empty when there is no such folder yet.
    [[nodiscard]] kernel::Result<std::vector<CustomPart>> List() const;
    [[nodiscard]] std::filesystem::path PathOf(const CustomPart& part) const;

    /// Saves a copy of the document as a part of the folder. It gets this material, or keeps its own without one. Its part
    /// number, supplier and notes also go into the properties of the copy, so that a bill of materials shows them.
    /// With `replace`, a part with the same name gets the new model. Assemblies that use it can take that over.
    [[nodiscard]] kernel::Result<CustomPart> Add(DocumentState state, CustomPart part, const std::optional<materials::Material>& material, bool replace) const;
    /// Changes the texts and the material. The model stays, and so does the name of the file.
    [[nodiscard]] kernel::Result<CustomPart> Change(const CustomPart& part, const std::optional<materials::Material>& material) const;
    /// Takes the part off the list. Its file stays, because assemblies can use it.
    [[nodiscard]] kernel::Result<bool> Remove(const std::string& file) const;

private:
    [[nodiscard]] std::string NewFileFor(const std::string& name) const;
    [[nodiscard]] kernel::Result<bool> Write(const std::vector<CustomPart>& parts) const;

    std::filesystem::path folder_;
};

} // namespace spark3d::document
