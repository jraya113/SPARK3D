#include "spark3d/document/presentation_step.hpp"

#include "spark3d/package/json_numbers.hpp"
#include "step_json.hpp"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <utility>

namespace spark3d::document {

namespace {

using nlohmann::json;

std::string TextIn(const json& object, const char* name) {
    const auto found = object.find(name);
    return found == object.end() ? std::string() : found->get<std::string>();
}

json ToJson(const StepFastener& fastener) {
    json j = FromOthers(fastener.others);
    j["name"] = fastener.name;
    j["size"] = fastener.size;
    j["torque"] = fastener.torque;
    j["count"] = fastener.count;
    return j;
}

json ToJson(const StepTool& tool) {
    json j = FromOthers(tool.others);
    j["name"] = tool.name;
    j["setting"] = tool.setting;
    j["count"] = tool.count;
    if (!tool.picture.empty()) {
        j["picture"] = tool.picture;
    }
    return j;
}

json ToJson(const StepNote& note) {
    json j = FromOthers(note.others);
    j["kind"] = note.kind;
    j["text"] = note.text;
    return j;
}

json ToJson(const StepAttachment& attachment) {
    json j = FromOthers(attachment.others);
    j["kind"] = attachment.kind;
    j["media"] = attachment.media;
    j["caption"] = attachment.caption;
    if (attachment.page > 0) {
        j["page"] = attachment.page;
    }
    return j;
}

StepFastener FastenerFrom(const json& j) {
    return {TextIn(j, "name"), TextIn(j, "size"), TextIn(j, "torque"), package::WholeNumber(j, "count", 1),
            OthersIn(j, {"name", "size", "torque", "count"})};
}

StepTool ToolFrom(const json& j) {
    return {TextIn(j, "name"), TextIn(j, "setting"), package::WholeNumber(j, "count", 1), TextIn(j, "picture"),
            OthersIn(j, {"name", "setting", "count", "picture"})};
}

StepNote NoteFrom(const json& j) {
    return {j.at("kind").get<std::string>(), TextIn(j, "text"), OthersIn(j, {"kind", "text"})};
}

StepAttachment AttachmentFrom(const json& j) {
    return {j.at("kind").get<std::string>(), j.at("media").get<std::string>(), TextIn(j, "caption"), package::WholeNumber(j, "page", 0),
            OthersIn(j, {"kind", "media", "caption", "page"})};
}

/// An empty list is not written, so that a step without instructions looks as it always did.
template <class Item>
void Write(json& step, const char* name, const std::vector<Item>& items) {
    if (!items.empty()) {
        json list = json::array();
        for (const auto& item : items) {
            list.push_back(ToJson(item));
        }
        step[name] = std::move(list);
    }
}

template <class Read>
auto ListIn(const json& step, const char* name, const Read& read) {
    std::vector<decltype(read(step))> out;
    if (const auto list = step.find(name); list != step.end()) {
        if (!list->is_array()) {
            throw std::runtime_error(std::string("\"") + name + "\" of a step is not a list");
        }
        std::transform(list->begin(), list->end(), std::back_inserter(out), read);
    }
    return out;
}

template <class Item>
void Append(std::vector<Item>& to, const std::vector<Item>& more) {
    to.insert(to.end(), more.begin(), more.end());
}

void AddInstructions(PresentationStep& to, const PresentationStep& from) {
    if (to.id.empty()) {
        to.id = from.id;
    }
    to.text += (to.text.empty() || from.text.empty() ? "" : "\n") + from.text;
    Append(to.fasteners, from.fasteners);
    Append(to.tools, from.tools);
    Append(to.notes, from.notes);
    Append(to.attachments, from.attachments);
    for (const auto& [name, text] : from.others) {
        const auto [there, isNew] = to.others.emplace(name, text);
        json both = isNew ? json() : json::parse(text);
        const json first = isNew ? json() : json::parse(there->second);
        if (both.is_object() && first.is_object()) {
            both.update(first);
            there->second = both.dump();
        }
    }
}

} // namespace

OtherValues OthersIn(const json& object, std::initializer_list<std::string_view> known) {
    OtherValues out;
    for (const auto& [name, value] : object.get_ref<const json::object_t&>()) {
        if (std::find(known.begin(), known.end(), name) == known.end()) {
            out.emplace(name, value.dump());
        }
    }
    return out;
}

json FromOthers(const OtherValues& others) {
    json out = json::object();
    for (const auto& [name, text] : others) {
        out[name] = json::parse(text);
    }
    return out;
}

json StepToJson(const PresentationStep& step) {
    json j = FromOthers(step.others);
    j["title"] = step.title;
    j["bodies"] = step.bodies;
    if (!step.id.empty()) {
        j["id"] = step.id;
    }
    if (!step.text.empty()) {
        j["text"] = step.text;
    }
    Write(j, "fasteners", step.fasteners);
    Write(j, "tools", step.tools);
    Write(j, "notes", step.notes);
    Write(j, "attachments", step.attachments);
    return j;
}

PresentationStep StepFromJson(const json& step) {
    PresentationStep out{step.at("title").get<std::string>(), step.at("bodies").get<std::vector<std::string>>()};
    out.id = TextIn(step, "id");
    out.text = TextIn(step, "text");
    out.fasteners = ListIn(step, "fasteners", FastenerFrom);
    out.tools = ListIn(step, "tools", ToolFrom);
    out.notes = ListIn(step, "notes", NoteFrom);
    out.attachments = ListIn(step, "attachments", AttachmentFrom);
    out.others = OthersIn(step, {"title", "bodies", "id", "text", "fasteners", "tools", "notes", "attachments"});
    return out;
}

bool PresentationStep::HasInstructions() const {
    return !id.empty() || !text.empty() || !fasteners.empty() || !tools.empty() || !notes.empty() || !attachments.empty() || !others.empty();
}

std::vector<PresentationStep> WithInstructions(const std::vector<PresentationStep>& before, std::vector<PresentationStep> changed) {
    std::map<std::string, std::size_t> placeOf; // Where each body is now
    for (std::size_t i = 0; i < changed.size(); ++i) {
        for (const auto& body : changed[i].bodies) {
            placeOf.emplace(body, i);
        }
    }
    std::set<std::string> seen; // A body that comes again, for example to be tightened, belongs to its first step.
    std::map<std::optional<std::size_t>, std::vector<PresentationStep>> behind; // Steps without a place, by the one before them
    std::optional<std::size_t> last;
    for (const auto& step : before) {
        std::optional<std::size_t> place;
        std::optional<std::size_t> after = last; // No place counts as before all steps.
        for (const auto& body : step.bodies) {
            const auto now = placeOf.find(body);
            if (now == placeOf.end()) {
                continue;
            }
            after = std::max(after, std::optional(now->second));
            if (seen.insert(body).second && !place) {
                place = now->second;
            }
        }
        last = place ? place : last;
        if (step.HasInstructions()) {
            if (place) {
                AddInstructions(changed[*place], step);
            } else {
                behind[after].push_back(step);
            }
        }
    }
    std::vector<PresentationStep> out = std::move(behind[std::nullopt]);
    for (std::size_t i = 0; i < changed.size(); ++i) {
        out.push_back(std::move(changed[i]));
        std::ranges::move(behind[i], std::back_inserter(out));
    }
    return out;
}

} // namespace spark3d::document
