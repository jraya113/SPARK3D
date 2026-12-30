#include "spark3d/document/presentation_file.hpp"

#include "animation_json.hpp"
#include "file_bytes.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/linked_file.hpp"
#include "spark3d/package/json_numbers.hpp"
#include "spark3d/package/package.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <set>
#include <stdexcept>
#include <utility>

namespace spark3d::document {

namespace {

using nlohmann::json;

constexpr const char* kFormatName = "SPARK3D presentation";
constexpr double kWidestSpacing = 1000.0;

json ToJson(const PresentationViews& all) {
    json views = json::array();
    for (const auto& view : all.views) {
        json moved = json::object();
        for (const auto& [body, by] : view.moved) {
            moved[body] = {by.x, by.y, by.z};
        }
        json j{{"id", view.id},
               {"name", view.name},
               {"spacing", view.spacing},
               {"moved", moved},
               {"trails", view.trails},
               {"hidden", view.hidden}};
        if (view.camera) {
            const auto& camera = *view.camera;
            j["camera"] = {{"position", camera.position},
                           {"focalPoint", camera.focalPoint},
                           {"viewUp", camera.viewUp},
                           {"parallelScale", camera.parallelScale},
                           {"viewAngle", camera.viewAngle},
                           {"parallelProjection", camera.parallelProjection}};
        }
        if (!view.animation.actions.empty()) {
            j["animation"] = AnimationToJson(view.animation);
        }
        if (!view.steps.empty()) {
            json steps = json::array();
            for (const auto& step : view.steps) {
                steps.push_back({{"title", step.title}, {"bodies", step.bodies}});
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
            view.camera = PresentationCamera{camera->at("position").get<std::array<double, 3>>(),
                                             camera->at("focalPoint").get<std::array<double, 3>>(),
                                             camera->at("viewUp").get<std::array<double, 3>>(),
                                             camera->at("parallelScale").get<double>(),
                                             camera->at("viewAngle").get<double>(),
                                             camera->at("parallelProjection").get<bool>()};
        }
        if (const auto actions = j.find("animation"); actions != j.end()) {
            view.animation = AnimationFromJson(*actions);
        }
        if (const auto steps = j.find("steps"); steps != j.end()) {
            for (const auto& step : *steps) {
                view.steps.push_back({step.at("title").get<std::string>(), step.at("bodies").get<std::vector<std::string>>()});
            }
        }
        all.views.push_back(std::move(view));
    }
    if (all.views.empty()) {
        throw std::runtime_error("there is no view");
    }
    return all;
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

kernel::Result<bool> SavePresentation(const PresentationFile& presentation, const std::filesystem::path& path) {
    using Out = kernel::Result<bool>;
    std::string text;
    try {
        const json j{{"format", kFormatName},
                     {"version", kPresentationFileVersion},
                     {"model", NameFrom(std::filesystem::absolute(path).parent_path(), presentation.model)},
                     {"shown", presentation.shown},
                     {"views", ToJson(presentation.views)},
                     {"properties", presentation.properties}};
        text = j.dump(1);
    } catch (const std::exception& ex) { // Text that is not UTF-8
        return Out::Failure(std::string("Cannot save: ") + ex.what());
    }
    const package::Entry entry{std::string(package::kPresentationEntry), std::move(text)};
    const auto bytes = package::Write({&entry, 1});
    return bytes ? WriteBytes(path, *bytes, "presentation") : Out::Failure("The presentation is too large to save");
}

kernel::Result<PresentationFile> LoadPresentation(const std::filesystem::path& path) {
    using Out = kernel::Result<PresentationFile>;
    const auto bytes = ReadBytes(path);
    if (!bytes) {
        return Out::Failure(bytes.error);
    }
    const auto package = package::Reader::Open(bytes.value);
    const auto text = package ? package->Read(package::kPresentationEntry) : std::nullopt;
    const json j = json::parse(text.value_or(std::string()), nullptr, false);
    if (!j.is_object() || j.value("format", json()) != kFormatName) {
        return Out::Failure("This file is not a SPARK3D presentation, or it is damaged");
    }
    try {
        if (package::WholeNumber(j.at("version")) > kPresentationFileVersion) {
            return Out::Failure("This presentation was saved by a newer version of SPARK3D");
        }
        PresentationFile out;
        out.model = LinkedFile(path, j.at("model").get<std::string>());
        out.views = ViewsFrom(j.at("views"));
        out.shown = package::WholeNumber(j.at("shown"));
        if (!out.views.Find(out.shown)) {
            out.shown = out.views.views.front().id;
        }
        out.properties = j.at("properties").get<std::map<std::string, std::string>>();
        return Out::Success(std::move(out));
    } catch (const std::exception& ex) {
        return Out::Failure(std::string("The presentation is damaged: ") + ex.what());
    }
}

} // namespace spark3d::document
