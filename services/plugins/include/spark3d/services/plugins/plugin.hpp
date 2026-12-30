#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/// Plugins add commands to SPARK3D. A plugin is data: a file plugin.json that says which questions each command asks,
/// scripts that get the answers and build features, and icons. Plugins can come from strangers, so everything in
/// them is checked here, and nothing in them runs before the person switches the plugin on.
namespace spark3d::services::plugins {

/// The version of plugin.json that this program reads.
inline constexpr int kApi = 1;

enum class FieldKind {
    Length, // In mm
    Angle,  // In degrees
    Number,
    Count, // A whole number
    YesNo,
    Choice,
    Text,
    Pick, // Faces, edges or bodies of the part
};

struct Field {
    FieldKind kind = FieldKind::Number;
    std::string name;  // The script finds the answer under it
    std::string label; // For the person
    /// For numbers. For YesNo, a value other than 0 is yes, and for Choice it is the place in the list.
    double value = 0.0;
    double min = 0.0;
    double max = 0.0;
    std::string text;
    std::vector<std::string> choices;
    bool picksFaces = false;
    bool picksEdges = false;
    bool picksBodies = false;
    bool many = false;     // More than one item
    bool optional = false; // May stay empty
};

struct Command {
    std::string id;
    std::string title;
    std::string tip;
    std::string script; // The JavaScript itself
    std::string icon;   // The PNG file itself, or empty
    std::string scriptFile;
    std::string iconFile;
    std::vector<Field> fields;
};

struct Plugin {
    std::string id;
    std::string name;
    std::string version;
    std::string author;
    std::string description;
    std::string manifest; // plugin.json as it was read
    std::vector<Command> commands;
};

/// Gives the content of a file of the plugin, which is never larger than `most` bytes. Empty when there is no such file.
using FileSource = std::function<std::optional<std::string>(const std::string& name, std::size_t most)>;

/// Reads and checks a plugin. The error says what is wrong with it in plain words.
[[nodiscard]] kernel::Result<Plugin> ReadPlugin(const FileSource& files);

/// True for a name that can stand in a path: small letters, digits, "-" and "_".
[[nodiscard]] bool IsId(std::string_view text);

} // namespace spark3d::services::plugins
