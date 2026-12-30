#pragma once

#include "spark3d/bim/bim_types.hpp"

#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace spark3d::bim {

/// One value in a STEP file (ISO 10303-21).
struct StepValue {
    enum class Kind { Nothing, Number, Text, Word, Reference, List };
    Kind kind = Kind::Nothing; // $ and * are nothing
    double number = 0.0;
    int id = 0;                   // Of a reference
    std::string text;             // UTF-8. A word is without its points, as in .METRE. Of a list: its type, if it has one
    std::vector<StepValue> items; // Of a list. A value with a type, as in IFCLABEL('a'), is only its value
    std::string measure;          // That type, such as IFCLABEL

    [[nodiscard]] bool IsNumber() const noexcept { return kind == Kind::Number; }
};

/// The entities of a STEP file. It keeps the text, and takes an entity apart when it is asked for.
class StepFile {
public:
    /// Fails when the text is no STEP file or ends too early.
    [[nodiscard]] static Result<StepFile> Read(std::string text);

    /// In the order of the file.
    [[nodiscard]] const std::vector<int>& Ids() const noexcept { return ids_; }
    /// Upper case. Empty when there is no such entity, or when it has several types.
    [[nodiscard]] std::string_view TypeOf(int id) const;
    /// Empty when there is no such entity.
    [[nodiscard]] std::vector<StepValue> ValuesOf(int id) const;
    /// One of the values, or nothing.
    [[nodiscard]] StepValue ValueOf(int id, std::size_t index) const;
    /// Such as IFC4
    [[nodiscard]] const std::string& Schema() const noexcept { return schema_; }
    /// That wrote the file, as it calls itself
    [[nodiscard]] const std::string& Program() const noexcept { return program_; }

private:
    struct Place {
        std::size_t type = 0;
        std::size_t typeLength = 0;
        std::size_t values = 0; // Of the opening bracket
    };
    std::string text_;
    std::string schema_;
    std::string program_;
    std::vector<int> ids_;
    std::unordered_map<int, Place> places_;
};

/// Text with quotes, as STEP files write it. Letters outside ASCII become \X2\ codes.
[[nodiscard]] std::string StepText(std::string_view utf8);

/// True for the 22 characters that IFC uses for an ID.
[[nodiscard]] bool IsIfcId(std::string_view id);
/// An ID for IFC that is always the same for the same name.
[[nodiscard]] std::string IfcIdFor(std::string_view name);

} // namespace spark3d::bim
