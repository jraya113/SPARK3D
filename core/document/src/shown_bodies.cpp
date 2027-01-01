// The finished bodies of documents that SPARK3D builds again each time: assemblies, sheets that lie flat, and molded parts.
// Other programs show the model with them. core/package/FILE_FORMAT.md describes them.
#include "shape_signatures.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/copy_names.hpp"
#include "spark3d/generators/library.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/package/documents.hpp"
#include "spark3d/package/revisions.hpp"
#include "stored_bodies.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <map>
#include <optional>
#include <set>
#include <utility>

namespace spark3d::document {

namespace {

using nlohmann::json;

/// Older programs would take the bodies for all of the model. They ignore a version that they do not know.
constexpr int kVersion = 3;
/// How far a place may differ that was worked out again. In millimeters, and for directions as a share
constexpr double kSamePlace = 1.0e-6;

using Marks = std::map<std::string, std::string>;

/// A placed part that still looks as its file says. The file has the bodies of one version, so another one is not in it. Even
/// the same one counts as another here, because the file does not say so to a program that looks only at the assembly.
bool IsAsPlaced(const std::vector<FeatureNode>& features, const BodyRecord& body) {
    const auto placed = ComponentOfBody(features, body.id);
    return placed.component && !placed.pattern && placed.component->componentConfiguration.empty() && placed.component->component &&
           !placed.component->component->shape.IsNull() && kernel::WayToCopy(placed.component->component->shape, body.shape);
}

bool IsAsImported(const FeatureNode& f, const BodyRecord& body) {
    return f.type == FeatureType::ImportedBody && f.outputBodyId == body.id &&
           std::all_of(body.faces.begin(), body.faces.end(), [&](const auto& face) { return face.sourceFeatureId == f.id; }) &&
           std::all_of(body.edges.begin(), body.edges.end(), [&](const auto& edge) { return edge.sourceFeatureId == f.id; });
}

/// The bodies that parts brought in and that are gone
std::vector<std::string> RemovedBodies(const std::vector<FeatureNode>& features, const std::vector<BodyRecord>& bodies) {
    std::set<std::string> left;
    for (const auto& body : bodies) {
        left.insert(body.id);
    }
    std::vector<std::string> out;
    for (const auto& f : features) {
        const bool brought = f.type == FeatureType::ImportedBody || (f.type == FeatureType::Component && f.component && !f.component->shape.IsNull());
        if (brought && IsActive(f) && f.error.empty() && !left.contains(f.outputBodyId)) {
            out.push_back(f.outputBodyId);
        }
    }
    return out;
}

/// True when the part is still what its files say. A copy that the document or a part of it keeps never changes.
bool IsCurrent(const ComponentPart& part) {
    if (generators::IsLibraryKey(part.file) || !part.copy.empty()) {
        return true;
    }
    ComponentPart alone;
    alone.file = part.file;
    alone.stamp = part.stamp;
    return IsAsRead(alone) &&
           std::all_of(part.children.begin(), part.children.end(), [](const auto& child) { return child.part && IsCurrent(*child.part); }) &&
           std::all_of(part.sources.begin(), part.sources.end(), [](const auto& source) { return source && IsCurrent(*source); });
}

/// The content of each part that the bodies were made from, by its name in the document. Empty when that is not known for one of
/// them: then nobody could tell later whether the bodies still belong to the parts.
std::optional<Marks> MarksOfParts(const std::vector<FeatureNode>& features, const std::vector<FeatureNode>& written) {
    Marks marks;
    std::map<const ComponentPart*, std::string> known; // The same part is often there many times.
    for (std::size_t i = 0; i < features.size(); ++i) {
        const FeatureNode& f = features[i];
        if (f.componentFile.empty() || generators::IsLibraryKey(f.componentFile) || !IsActive(f)) {
            continue;
        }
        if (!f.component || !IsUsable(*f.component)) {
            return std::nullopt;
        }
        auto mark = known.find(f.component.get());
        if (mark == known.end()) {
            mark = known.emplace(f.component.get(), !f.component->copy.empty()  ? written[i].componentContent
                                                    : IsCurrent(*f.component) ? package::ContentAt(PresentPath(f.componentFile))
                                                                              : std::string()).first;
        }
        const auto [place, isNew] = marks.emplace(written[i].componentFile, mark->second);
        if (mark->second.empty() || (!isNew && place->second != mark->second)) {
            return std::nullopt;
        }
    }
    return marks;
}

/// What the file that is saved again had, as long as it was made from the same features and parts. Building a body again
/// can change the last digits of its numbers, and then the file would change without a reason.
class Earlier {
public:
    Earlier(const std::filesystem::path& path, const std::string& history, const std::optional<Marks>& parts) {
        file_ = package::IsThere(path) ? package::OpenAt(path) : std::nullopt;
        const auto text = file_ ? file_->Read(package::kShapesEntry) : std::nullopt;
        const json shapes = text && !package::IsTooDeep(*text) ? json::parse(*text, nullptr, false) : json();
        if (!shapes.is_object() || shapes.value("version", json()) != kVersion || shapes.value("history", json()) != history ||
            shapes.value("parts", json()) != (parts ? json(*parts) : json())) {
            return;
        }
        for (const auto& item : shapes.value("bodies", json::array())) {
            if (item.is_object() && item.value("id", json()).is_string()) {
                items_.emplace(item.at("id").get<std::string>(), item);
            }
        }
    }

    struct Body {
        std::string brep;
        json signatures;
    };
    [[nodiscard]] std::optional<Body> Same(const BodyRecord& body) const {
        const auto item = items_.find(body.id);
        if (item == items_.end()) {
            return std::nullopt;
        }
        try {
            Body out{{}, SignaturesOf(item->second)};
            if (!IsInOrder(MatchSignatures(item->second.at("faces"), body.faces), body.faces.size()) ||
                !IsInOrder(MatchSignatures(item->second.at("edges"), body.edges), body.edges.size())) {
                return std::nullopt;
            }
            auto brep = file_->Read(item->second.at("file").get<std::string>());
            if (!brep) {
                return std::nullopt;
            }
            out.brep = std::move(*brep);
            return out;
        } catch (const std::exception&) {
            return std::nullopt; // Damaged, so the body is written anew.
        }
    }

    /// `place` as the file has it, when it is the same one
    [[nodiscard]] json SamePlace(const std::string& body, const json& place) const {
        const auto item = items_.find(body);
        const json old = item == items_.end() ? json() : item->second.value("place", json());
        for (const char* key : {"origin", "normal", "xDir"}) {
            const json now = place.at(key);
            const json before = old.is_object() ? old.value(key, json()) : json();
            if (!before.is_array() || before.size() != now.size()) {
                return place;
            }
            for (std::size_t i = 0; i < now.size(); ++i) {
                if (!before[i].is_number() || std::abs(before[i].get<double>() - now[i].get<double>()) > kSamePlace) {
                    return place;
                }
            }
        }
        return old;
    }

private:
    static bool IsInOrder(const std::vector<std::size_t>& places, std::size_t count) {
        for (std::size_t i = 0; i < places.size(); ++i) {
            if (places[i] != i) {
                return false;
            }
        }
        return places.size() == count;
    }

    std::optional<package::Reader> file_;
    std::map<std::string, json> items_;
};

json ToJson(const kernel::Plane3& place) {
    const auto list = [](const kernel::Vec3& v) { return json{v.x, v.y, v.z}; };
    return {{"origin", list(place.origin)}, {"normal", list(place.normal)}, {"xDir", list(place.xDir)}};
}

/// The bodies with a shape in the file so far
struct Written {
    std::map<std::string, const BodyRecord*> byId;
    std::map<const ComponentPart*, const BodyRecord*> parts; // The first of each part that looks as the part does
};

/// Copies of parts can be many and large, so they only say what they are copies of.
std::optional<json> CopyItem(const FinishedBodies& finished, const BodyRecord& body, const Written& written) {
    const auto placed = ComponentOfBody(finished.features, body.id);
    if (!placed.component || placed.mirrored) {
        return std::nullopt;
    }
    const auto item = [&body](const std::string& original, const kernel::Plane3& place) {
        return json{{"id", body.id}, {"name", body.name}, {"copyOf", original}, {"place", ToJson(place)}};
    };
    // The part itself, when it still looks as its file says
    const auto& component = *placed.component;
    const bool isThere = std::find(finished.removed.begin(), finished.removed.end(), component.outputBodyId) == finished.removed.end();
    if (placed.pattern && isThere && component.component &&
        std::none_of(finished.bodies.begin(), finished.bodies.end(), [&](const auto& b) { return b.id == component.outputBodyId; })) {
        if (const auto place = kernel::WayToCopy(component.component->shape, body.shape)) {
            return item(component.outputBodyId, MotionBetween(component.plane, *place));
        }
    }
    // Or the part as the assembly changed it
    if (const auto changed = placed.pattern ? written.byId.find(placed.pattern->targetBodyId) : written.byId.end(); changed != written.byId.end()) {
        if (const auto way = kernel::WayToCopy(changed->second->shape, body.shape)) {
            return item(changed->first, *way);
        }
    }
    // Or the same part elsewhere in the assembly
    if (const auto first = written.parts.find(component.component.get()); first != written.parts.end()) {
        if (const auto way = kernel::WayToCopy(first->second->shape, body.shape)) {
            return item(first->second->id, *way);
        }
    }
    return std::nullopt;
}

} // namespace

std::shared_ptr<const FinishedBodies> BodiesToKeep(const std::vector<FeatureNode>& features, const std::vector<BodyRecord>& bodies) {
    const bool isPart = std::none_of(features.begin(), features.end(), [](const FeatureNode& f) {
        return !f.componentFile.empty() || f.type == FeatureType::Constraint;
    });
    if (isPart) {
        const bool displayOnly = std::any_of(bodies.begin(), bodies.end(), [](const BodyRecord& b) { return b.openBends || b.molded; });
        return std::make_shared<const FinishedBodies>(FinishedBodies{features, bodies, displayOnly, {}});
    }
    FinishedBodies finished{features, {}, true, RemovedBodies(features, bodies)};
    bool isPlain = finished.removed.empty();
    for (const auto& body : bodies) {
        if (IsAsPlaced(features, body)) {
            continue; // The file of the part has it.
        }
        isPlain = isPlain && std::any_of(features.begin(), features.end(), [&](const FeatureNode& f) { return IsAsImported(f, body); });
        finished.bodies.push_back(body);
    }
    return isPlain ? nullptr : std::make_shared<const FinishedBodies>(std::move(finished));
}

std::vector<package::Entry> StoreShownBodies(
    const FinishedBodies& finished, const std::string& history, const std::vector<FeatureNode>& written, const std::filesystem::path& path) {
    const bool hasParts = std::any_of(finished.features.begin(), finished.features.end(), [](const auto& f) { return !f.componentFile.empty(); });
    const auto parts = hasParts ? MarksOfParts(finished.features, written) : std::nullopt;
    if (hasParts && !parts) {
        return {};
    }
    const Earlier earlier(path, history, parts);
    std::vector<package::Entry> entries(1);
    Written withShape;
    json bodies = json::array();
    for (const auto& body : finished.bodies) {
        if (auto copy = CopyItem(finished, body, withShape)) {
            (*copy)["place"] = earlier.SamePlace(body.id, copy->at("place"));
            bodies.push_back(std::move(*copy));
            continue;
        }
        auto same = earlier.Same(body);
        if (!same) {
            auto brep = kernel::KernelAdapter::SerializeBrepWithoutDisplay(body.shape);
            if (!brep) {
                return {};
            }
            same = Earlier::Body{std::move(brep.value), json::object()};
        }
        const std::string file = ShapeEntry(entries.size());
        bodies.push_back(ItemOf(body, file, same->signatures));
        entries.push_back({file, std::move(same->brep)});
        withShape.byId.emplace(body.id, &body);
        const auto placed = ComponentOfBody(finished.features, body.id);
        if (placed.component && placed.component->component && kernel::WayToCopy(placed.component->component->shape, body.shape)) {
            withShape.parts.emplace(placed.component->component.get(), &body);
        }
    }
    // Other programs show these names, and "Mirror1" does not say which part it is.
    std::vector<std::string> ids;
    for (const auto& body : finished.bodies) {
        ids.push_back(body.id);
    }
    const auto names = NamesOfCopies(finished.features, ids);
    for (auto& body : bodies) {
        if (const auto name = names.find(body.at("id").get<std::string>()); name != names.end()) {
            body["name"] = name->second;
        }
    }
    json shapes{{"version", kVersion}, {"history", history}, {"displayOnly", true}, {"bodies", std::move(bodies)}};
    if (parts) {
        shapes["parts"] = *parts;
    }
    if (!finished.removed.empty()) {
        shapes["removed"] = finished.removed;
    }
    entries.front() = {std::string(package::kShapesEntry), shapes.dump(1), kVersion};
    return entries;
}

} // namespace spark3d::document
