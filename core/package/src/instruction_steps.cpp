#include "spark3d/package/instruction_steps.hpp"

#include "spark3d/package/instruction_program.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstddef>
#include <map>
#include <string_view>
#include <utility>

namespace spark3d::package {

namespace {

using Json = nlohmann::json;

constexpr std::size_t kMostSteps = 2000;
constexpr std::size_t kMostNodes = 100000;
constexpr int kNewestVersion = 2;

std::string TextIn(const Json& object, const char* name) {
    const auto found = object.is_object() ? object.find(name) : object.end();
    return object.is_object() && found != object.end() && found->is_string() ? found->get<std::string>() : std::string();
}

int NumberIn(const Json& object, const char* name, int fallback) {
    const auto found = object.is_object() ? object.find(name) : object.end();
    if (!object.is_object() || found == object.end() || !found->is_number()) {
        return fallback;
    }
    const double value = found->get<double>();
    return value >= 0.0 && value <= 1.0e6 ? static_cast<int>(value) : fallback;
}

const Json& ListIn(const Json& object, const char* name) {
    static const Json kNone = Json::array();
    const auto found = object.is_object() ? object.find(name) : object.end();
    return object.is_object() && found != object.end() && found->is_array() ? *found : kNone;
}

/// The shapes of each node by its ID. An assembly has those of all parts in it.
class Nodes {
public:
    std::vector<std::string> Add(const Json& list) {
        std::vector<std::string> all;
        for (const auto& node : list) {
            if (++count_ > kMostNodes) {
                break;
            }
            auto shapes = Add(ListIn(node, "children"));
            if (auto own = TextIn(node, "shape"); !own.empty()) {
                shapes.push_back(std::move(own));
            }
            all.insert(all.end(), shapes.begin(), shapes.end());
            shapes_.emplace(TextIn(node, "id"), std::move(shapes));
        }
        return all;
    }
    [[nodiscard]] std::vector<std::string> Of(const Json& ids) const {
        std::vector<std::string> out;
        for (const auto& id : ids) {
            const auto found = id.is_string() ? shapes_.find(id.get<std::string>()) : shapes_.end();
            if (found != shapes_.end()) {
                out.insert(out.end(), found->second.begin(), found->second.end());
            }
        }
        return out;
    }

private:
    std::map<std::string, std::vector<std::string>> shapes_;
    std::size_t count_ = 0;
};

std::string Need(const Json& item, const char* detail, const char* setting) {
    std::string out = TextIn(item, "name");
    for (const auto& [text, before] : {std::pair(TextIn(item, detail), " "), std::pair(TextIn(item, setting), ", ")}) {
        if (!text.empty()) {
            out += before + text;
        }
    }
    const int count = NumberIn(item, "count", 1);
    return count > 1 ? std::to_string(count) + " x " + out : out;
}

void AddAttachments(const Json& list, InstructionStep& step) {
    for (const auto& item : list) {
        const auto media = TextIn(item, "media");
        if (media.empty() || media.find_first_of("/\\") != std::string::npos) {
            continue;
        }
        const auto kind = TextIn(item, "kind");
        if (kind == "picture" && step.picture.empty()) {
            step.picture = "media/" + media;
        } else if (kind == "drawing" && step.drawing.empty() && (media.ends_with(".pdf") || media.ends_with(".PDF"))) {
            step.drawing = "media/" + media;
            step.drawingPage = std::max(1, NumberIn(item, "page", 1));
        }
    }
}

InstructionStep StepIn(const Json& from, const Nodes& nodes) {
    InstructionStep step;
    step.title = TextIn(from, "title");
    step.text = TextIn(from, "text");
    step.shapes = nodes.Of(ListIn(from, "parts"));
    for (const auto& fastener : ListIn(from, "fasteners")) {
        step.needs.push_back(Need(fastener, "size", "torque"));
    }
    for (const auto& tool : ListIn(from, "tools")) {
        step.needs.push_back(Need(tool, "", "setting"));
    }
    for (const auto& note : ListIn(from, "notes")) {
        step.notes.push_back({TextIn(note, "kind"), TextIn(note, "text")});
    }
    AddAttachments(ListIn(from, "attachments"), step);
    return step;
}

} // namespace

std::optional<InstructionSteps> ReadInstructionSteps(const Reader& file, std::string& problem) {
    const auto text = file.Read("project.json");
    const Json project = text && !IsTooDeep(*text) ? Json::parse(*text, nullptr, false) : Json();
    if (!project.is_object() || TextIn(project, "format") != "Instructor project") {
        problem = std::string("This is no instruction from ") + kInstructionProgram + ", or it is damaged";
        return std::nullopt;
    }
    if (NumberIn(project, "version", kNewestVersion + 1) > kNewestVersion) {
        problem = std::string("A newer version of ") + kInstructionProgram + " made this instruction";
        return std::nullopt;
    }
    InstructionSteps out;
    out.title = TextIn(project, "title");
    Nodes nodes;
    if (const auto model = project.find("model"); model != project.end()) {
        out.shapes = nodes.Add(ListIn(*model, "nodes"));
    }
    for (const auto& step : ListIn(project, "steps")) {
        if (out.steps.size() == kMostSteps) {
            break;
        }
        out.steps.push_back(StepIn(step, nodes));
    }
    return out;
}

} // namespace spark3d::package
