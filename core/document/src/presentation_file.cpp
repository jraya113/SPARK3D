#include "spark3d/document/presentation_file.hpp"

#include "animation_json.hpp"
#include "file_bytes.hpp"
#include "step_json.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/linked_file.hpp"
#include "spark3d/package/json_numbers.hpp"
#include "spark3d/package/json_texts.hpp"
#include "spark3d/package/revisions.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <functional>
#include <set>
#include <stdexcept>
#include <utility>

namespace spark3d::document {

namespace {

using nlohmann::json;

constexpr const char* kFormatName = "SPARK3D presentation";
constexpr double kWidestSpacing = 1000.0;

json ToJson(const PresentationCamera& camera) {
    json j = FromOthers(camera.others);
    j["position"] = camera.position;
    j["focalPoint"] = camera.focalPoint;
    j["viewUp"] = camera.viewUp;
    j["parallelScale"] = camera.parallelScale;
    j["viewAngle"] = camera.viewAngle;
    j["parallelProjection"] = camera.parallelProjection;
    return j;
}

PresentationCamera CameraFrom(const json& j) {
    return {j.at("position").get<std::array<double, 3>>(),
            j.at("focalPoint").get<std::array<double, 3>>(),
            j.at("viewUp").get<std::array<double, 3>>(),
            j.at("parallelScale").get<double>(),
            j.at("viewAngle").get<double>(),
            j.at("parallelProjection").get<bool>(),
            OthersIn(j, {"position", "focalPoint", "viewUp", "parallelScale", "viewAngle", "parallelProjection"})};
}

json ToJson(const PresentationViews& all) {
    json views = json::array();
    for (const auto& view : all.views) {
        json moved = json::object();
        for (const auto& [body, by] : view.moved) {
            moved[body] = {by.x, by.y, by.z};
        }
        json j = FromOthers(view.others);
        j["id"] = view.id;
        j["name"] = view.name;
        j["spacing"] = view.spacing;
        j["moved"] = std::move(moved);
        j["trails"] = view.trails;
        j["hidden"] = view.hidden;
        if (view.camera) {
            j["camera"] = ToJson(*view.camera);
        }
        if (!view.animation.actions.empty()) {
            j["animation"] = AnimationToJson(view.animation);
        }
        if (!view.steps.empty()) {
            json steps = json::array();
            for (const auto& step : view.steps) {
                steps.push_back(StepToJson(step));
            }
            j["steps"] = std::move(steps);
        }
        views.push_back(std::move(j));
    }
    return views;
}

PresentationViews ViewsFrom(const json& views) {
    PresentationViews all;
    std::set<int> ids;
    for (const auto& j : views) {
        PresentationView view;
        view.id = package::WholeNumber(j.at("id"));
        if (view.id < 1 || !ids.insert(view.id).second) {
            throw std::runtime_error("two views have the same number");
        }
        view.name = j.at("name").get<std::string>();
        view.spacing = std::clamp(j.at("spacing").get<double>(), 0.0, kWidestSpacing);
        for (const auto& [body, by] : j.at("moved").items()) {
            view.moved[body] = {by.at(0).get<double>(), by.at(1).get<double>(), by.at(2).get<double>()};
        }
        view.trails = j.at("trails").get<bool>();
        view.hidden = j.at("hidden").get<std::vector<std::string>>();
        if (const auto camera = j.find("camera"); camera != j.end()) {
            view.camera = CameraFrom(*camera);
        }
        if (const auto actions = j.find("animation"); actions != j.end()) {
            view.animation = AnimationFromJson(*actions);
        }
        if (const auto steps = j.find("steps"); steps != j.end()) {
            for (const auto& step : *steps) {
                view.steps.push_back(StepFromJson(step));
            }
        }
        view.others = OthersIn(j, {"id", "name", "spacing", "moved", "trails", "hidden", "camera", "animation", "steps"});
        all.views.push_back(std::move(view));
    }
    if (all.views.empty()) {
        throw std::runtime_error("there is no view");
    }
    return all;
}

/// An older program would drop the instructions without a word, so it must not open the file.
int VersionOf(const PresentationViews& all) {
    const bool hasInstructions = std::ranges::any_of(all.views, [](const auto& view) {
        return std::ranges::any_of(view.steps, &PresentationStep::HasInstructions);
    });
    return hasInstructions ? kPresentationFileVersion : kPlainPresentationVersion;
}

json ToJson(const PresentationFile& presentation, const std::filesystem::path& path) {
    json properties = package::ValuesFor<json>(presentation.properties);
    properties.update(FromOthers(presentation.otherProperties));
    json j = FromOthers(presentation.others);
    j["format"] = kFormatName;
    j["version"] = VersionOf(presentation.views);
    j["model"] = NameFrom(path, presentation.model);
    j["shown"] = presentation.shown;
    j["views"] = ToJson(presentation.views);
    j["properties"] = std::move(properties);
    return j;
}

/// The names of the media that the steps use
std::set<std::string, std::less<>> UsedMedia(const PresentationViews& all) {
    std::set<std::string, std::less<>> out;
    for (const auto& view : all.views) {
        for (const auto& step : view.steps) {
            for (const auto& attachment : step.attachments) {
                out.insert(attachment.media);
            }
            for (const auto& tool : step.tools) {
                out.insert(tool.picture);
            }
        }
    }
    return out;
}

void AddTexts(const json& value, std::set<std::string, std::less<>>& out) {
    if (value.is_string()) {
        out.insert(value.get<std::string>());
    } else if (value.is_structured()) {
        for (const auto& item : value) {
            AddTexts(item, out);
        }
    }
}

/// All texts in the values that this program does not know. One of them can be the name of a file in the media.
std::set<std::string, std::less<>> UnknownTexts(const PresentationFile& presentation) {
    std::set<std::string, std::less<>> out;
    const auto add = [&out](const auto& item) { AddTexts(FromOthers(item.others), out); };
    add(presentation);
    AddTexts(FromOthers(presentation.otherProperties), out);
    for (const auto& view : presentation.views.views) {
        add(view);
        if (view.camera) {
            add(*view.camera);
        }
        for (const auto& step : view.steps) {
            add(step);
            std::ranges::for_each(step.fasteners, add);
            std::ranges::for_each(step.tools, add);
            std::ranges::for_each(step.notes, add);
            std::ranges::for_each(step.attachments, add);
        }
    }
    return out;
}

struct OtherFiles {
    std::vector<package::PackedEntry> kept; // The media in use, and what this program does not know
    std::vector<package::PackedEntry> unused;
};

/// `before` are files that were left out earlier.
kernel::Result<OtherFiles> FilesOf(const PresentationFile& presentation, const std::vector<package::PackedEntry>* before) {
    using Out = kernel::Result<OtherFiles>;
    const auto used = UsedMedia(presentation.views);
    const auto isKept = [&used, unknown = UnknownTexts(presentation)](std::string_view name) {
        const auto file = name.starts_with(package::kMediaFolder) ? name.substr(package::kMediaFolder.size()) : std::string_view();
        return file.empty() || used.contains(file) || unknown.contains(file);
    };
    std::vector<package::PackedEntry> files;
    if (!presentation.filesFrom.empty() &&
        package::KindAt(presentation.filesFrom).value_or(package::Kind::Presentation) == package::Kind::Presentation) {
        std::string problem;
        auto found = package::EntriesAt(
            presentation.filesFrom,
            [&](std::string_view name) {
                return name != package::kPresentationEntry && name != package::kReleasedEntry && (before || isKept(name));
            },
            problem);
        if (!found && std::ranges::any_of(used, [](const auto& name) { return !name.empty(); })) {
            return Out::Failure("Its pictures and other files cannot be read. " + problem);
        }
        files = std::move(found).value_or(std::vector<package::PackedEntry>());
    }
    for (const auto& entry : before ? *before : std::vector<package::PackedEntry>()) {
        if (std::ranges::find(files, entry.name, &package::PackedEntry::name) == files.end()) {
            files.push_back(entry);
        }
    }
    std::ranges::sort(files, {}, &package::PackedEntry::name);
    OtherFiles out;
    for (auto& entry : files) {
        (isKept(entry.name) ? out.kept : out.unused).push_back(std::move(entry));
    }
    return Out::Success(std::move(out));
}

} // namespace

const PresentationView* PresentationViews::Find(int id) const {
    const auto it = std::find_if(views.begin(), views.end(), [id](const auto& view) { return view.id == id; });
    return it == views.end() ? nullptr : &*it;
}

PresentationView* PresentationViews::Find(int id) {
    return const_cast<PresentationView*>(std::as_const(*this).Find(id));
}

int PresentationViews::Add(PresentationView view) {
    view.id = 1;
    for (const auto& other : views) {
        view.id = std::max(view.id, other.id + 1);
    }
    views.push_back(std::move(view));
    return views.back().id;
}

std::string PresentationViews::FreeName(const std::string& wanted) const {
    const auto isTaken = [this](const std::string& name) {
        return std::any_of(views.begin(), views.end(), [&](const auto& view) { return view.name == name; });
    };
    std::string name = wanted;
    for (int number = 2; isTaken(name); ++number) {
        name = wanted + " " + std::to_string(number);
    }
    return name;
}

std::string SerializeViews(const PresentationViews& views) {
    return ToJson(views).dump();
}

kernel::Result<PresentationViews> ParseViews(std::string_view text) {
    using Out = kernel::Result<PresentationViews>;
    try {
        return Out::Success(ViewsFrom(json::parse(text)));
    } catch (const std::exception& ex) {
        return Out::Failure(std::string("The presentation is damaged: ") + ex.what());
    }
}

kernel::Result<bool> SavePresentation(const PresentationFile& presentation, const std::filesystem::path& path,
                                      std::vector<package::PackedEntry>* unused) {
    using Out = kernel::Result<bool>;
    std::string text;
    try {
        text = ToJson(presentation, path).dump(1);
    } catch (const std::exception& ex) { // Text that is not UTF-8
        return Out::Failure(std::string("Cannot save: ") + ex.what());
    }
    auto files = FilesOf(presentation, unused);
    if (!files) {
        return Out::Failure("The presentation was not saved. " + files.error);
    }
    auto saved = SaveEntries(path, package::Kind::Presentation,
                             {{std::string(package::kPresentationEntry), std::move(text), VersionOf(presentation.views)}}, "presentation",
                             std::move(files.value.kept));
    if (saved && unused) {
        *unused = std::move(files.value.unused);
    }
    return saved;
}

kernel::Result<PresentationFile> LoadPresentation(const std::filesystem::path& path) {
    using Out = kernel::Result<PresentationFile>;
    const auto opened = OpenEntries(path, package::kPresentationEntry, "presentation");
    if (!opened) {
        return Out::Failure(opened.error);
    }
    const json j = json::parse(opened.value.text, nullptr, false);
    if (!j.is_object() || j.value("format", json()) != kFormatName) {
        return Out::Failure("This file is not a Spark Designer presentation, or it is damaged");
    }
    try {
        if (package::WholeNumber(j.at("version")) > kPresentationFileVersion) {
            return Out::Failure("This presentation was saved by a newer version of Spark Designer");
        }
        PresentationFile out;
        out.model = LinkedFile(path, j.at("model").get<std::string>());
        out.views = ViewsFrom(j.at("views"));
        out.shown = package::WholeNumber(j.at("shown"));
        if (!out.views.Find(out.shown)) {
            out.shown = out.views.views.front().id;
        }
        for (const auto& [name, value] : j.at("properties").get_ref<const json::object_t&>()) {
            const bool isText = value.is_string() || value.is_structured();
            (isText ? out.properties : out.otherProperties).emplace(name, package::TextFrom(value));
        }
        out.others = OthersIn(j, {"format", "version", "model", "shown", "views", "properties"});
        out.filesFrom = path;
        return Out::Success(std::move(out));
    } catch (const std::exception& ex) {
        return Out::Failure(std::string("The presentation is damaged: ") + ex.what());
    }
}

} // namespace spark3d::document
