#include "spark3d/services/plugins/plugin.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <optional>

namespace spark3d::services::plugins {

namespace {

constexpr const char* kScriptFile = "script.js";
constexpr const char* kScript = R"(// This script makes a plate with a hole in it. Change it to what you need.
//
// "values" has the answers from the panel, under the names in addon.json.
const { length, width, thickness, hole } = values;

// An error shows its text in the panel, and the part stays as it was.
if (hole >= Math.min(length, width)) throw new Error("The hole is larger than the plate");

// "model" has the same commands as the Scripts window. A second shape inside the first one is a hole.
const outline = model.sketch("XY", [
    { kind: "rectangle", center: [0, 0], width: length, height: width },
    { kind: "circle", center: [0, 0], radius: hole / 2 }
], { name: "Outline" });
model.extrude(outline, thickness, { name: "Plate" });

// This line appears below the fields.
print("The plate has", ((length * width - Math.PI * hole * hole / 4) * thickness / 1000).toFixed(1), "cm3");
)";

std::string IdFrom(const std::string& name) {
    constexpr std::size_t kLongest = 40;
    std::string id;
    for (const char c : name) {
        const bool isCapital = c >= 'A' && c <= 'Z';
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || isCapital) {
            id += isCapital ? static_cast<char>(c - 'A' + 'a') : c;
        } else if (!id.empty() && id.back() != '-') {
            id += '-';
        }
    }
    id.resize(std::min(id.size(), kLongest));
    while (id.ends_with('-')) {
        id.pop_back();
    }
    return id.empty() ? "my-add-on" : id;
}

} // namespace

kernel::Result<Plugin> NewPlugin(const std::string& name) {
    using json = nlohmann::ordered_json;
    const auto length = [](const char* id, const char* label, double value) {
        return json{{"name", id}, {"label", label}, {"kind", "length"}, {"value", value}};
    };
    const json manifest{{"api", 1},
                        {"id", IdFrom(name)},
                        {"name", name},
                        {"version", "0.1"},
                        {"description", "Say here what the add-on is for."},
                        {"commands",
                         {{{"id", "make"},
                           {"title", name},
                           {"tip", "Say here what the command does"},
                           {"script", kScriptFile},
                           {"fields",
                            {length("length", "Length", 60.0), length("width", "Width", 40.0), length("thickness", "Thickness", 5.0),
                             length("hole", "Hole diameter", 10.0)}}}}}};
    const std::string text = manifest.dump(4, ' ', false, json::error_handler_t::replace) + "\n";
    return ReadPlugin([&](const std::string& file, std::size_t) -> std::optional<std::string> {
        return file == kManifestFile ? std::optional(text) : file == kScriptFile ? std::optional(std::string(kScript)) : std::nullopt;
    });
}

} // namespace spark3d::services::plugins
