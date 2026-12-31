#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/// Plugins add commands to SPARK3D. People see them as "add-ons". A plugin has a file addon.json that says which
/// questions each command asks, and is one of two kinds:
/// - Scripts that get the answers and build features. They reach nothing but the open part.
/// - A program that SPARK3D starts and exchanges messages with (AddonHost in ui/desktop). It can do whatever the person
///   can do.
/// Plugins can come from strangers, so everything in addon.json is checked here, and nothing in a plugin runs before
/// the person switches it on.
namespace spark3d::services::plugins {

/// The version of addon.json that this program reads. Those with a program need 2 at least.
inline constexpr int kApi = 2;
inline constexpr const char* kManifestFile = "addon.json";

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

/// The documents on which a command works
enum class Place { Part,
                   Assembly,
                   Anywhere };

struct Command {
    std::string id;
    std::string title;
    std::string tip;
    std::string group;  // The panel of the ribbon. Empty for the one with the name of the plugin
    Place place = Place::Part;
    std::string script; // The JavaScript itself. Empty when the plugin has a program, or the command a builder
    /// What makes the geometry in place of a script, by its name in core/trade. Only for a plugin that is part of SPARK3D
    std::string builder;
    std::string iconName; // The same: an icon of SPARK3D
    std::string icon;   // The PNG file itself, or empty
    std::string scriptFile;
    std::string iconFile;
    std::vector<Field> fields;
};

/// A file of a plugin with a program. The name can have folders, with "/" between them.
struct PackedFile {
    std::string name;
    std::string content;
};

struct Plugin {
    std::string id;
    std::string name;
    std::string version;
    std::string author;
    std::string description;
    std::string manifest; // addon.json as it was read
    std::vector<Command> commands;
    std::string windowsProgram; // Names of files, or empty
    std::string linuxProgram;
    std::string runsWith; // What starts the file, such as "python", or empty when the file starts by itself
    bool isBuiltIn = false; // It is part of SPARK3D, and not in a folder of the person
    std::vector<PackedFile> files; // All files of a plugin with a program. Only OpenPlugin fills them in.

    /// Whether it is code that can do whatever the person can do
    [[nodiscard]] bool HasProgram() const { return !windowsProgram.empty() || !linuxProgram.empty(); }
    /// The one for this computer, or empty
    [[nodiscard]] const std::string& Program() const;
};

/// Gives the content of a file of the plugin, which is never larger than `most` bytes. Empty when there is no such file.
using FileSource = std::function<std::optional<std::string>(const std::string& name, std::size_t most)>;

/// Reads and checks a plugin. The error says what is wrong with it in plain words.
/// `isBuiltIn` only for files that are part of SPARK3D.
[[nodiscard]] kernel::Result<Plugin> ReadPlugin(const FileSource& files, bool isBuiltIn = false);

/// A small plugin with a script that explains itself, for whoever wants to write one. Its ID is made from the name.
[[nodiscard]] kernel::Result<Plugin> NewPlugin(const std::string& name);

/// Reads fields that a running plugin asks for, a JSON list as in addon.json.
[[nodiscard]] kernel::Result<std::vector<Field>> ReadFields(const std::string& list);

/// True for the name of a file that stays inside the folder of the plugin and that every system can write.
[[nodiscard]] bool IsInnerFile(std::string_view name);

/// True for a name that can stand in a path: small letters, digits, "-" and "_".
[[nodiscard]] bool IsId(std::string_view text);

} // namespace spark3d::services::plugins
