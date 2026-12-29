#include "stored_bodies.hpp"

#include "shape_signatures.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/package/json_numbers.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <exception>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace spark3d::document {

namespace {

using nlohmann::json;

/// Raise it when an older program could misread the entries. It then builds the bodies itself.
constexpr int kVersion = 2;
/// Files before version 2 know the faces and edges only by their order.
constexpr int kWithSignatures = 2;
/// Threads that were cut before are built again, because many of them were drawn wrong.
constexpr int kThreads = 2;
constexpr const char* kFolder = "shapes/";
constexpr std::array kRoles{"generated", "modified", "split"}; // In the order of TopoRole

/// `signatures` are those of the same shape in the file that it came from, or null.
template <typename Ref>
json ToJson(const std::vector<Ref>& refs, const json& signatures) {
    json out = json::array();
    for (const auto& ref : refs) {
        const auto index = out.size();
        json item{{"id", ref.id}, {"from", ref.sourceFeatureId}, {"role", kRoles.at(static_cast<std::size_t>(ref.role))}};
        if (!ref.parentId.empty()) {
            item["parent"] = ref.parentId;
        }
        item["mapIndex"] = index;
        json signature = signatures.is_array() ? signatures.at(index) : SignatureOf(ref.info);
        if (!signature.is_null()) {
            item["sig"] = std::move(signature);
        }
        out.push_back(std::move(item));
    }
    return out;
}

template <typename Ref>
void TakeNames(std::vector<Ref>& refs, const json& names, bool hasSignatures, std::set<std::string>& usedIds) {
    std::vector<std::size_t> places;
    if (hasSignatures) {
        places = MatchSignatures(names, refs);
    } else {
        places.resize(names.size());
        std::iota(places.begin(), places.end(), std::size_t{0});
    }
    if (names.size() != refs.size() || places.size() != refs.size()) {
        throw std::runtime_error("the shape has other faces or edges");
    }
    for (std::size_t i = 0; i < refs.size(); ++i) {
        const json& item = names.at(i);
        Ref& ref = refs[places[i]];
        ref.id = item.at("id").get<std::string>();
        ref.parentId = item.value("parent", std::string());
        ref.sourceFeatureId = item.at("from").get<std::string>();
        const auto role = std::find(kRoles.begin(), kRoles.end(), item.at("role").get<std::string>());
        if (role == kRoles.end()) {
            throw std::runtime_error("unknown role");
        }
        ref.role = static_cast<TopoRole>(role - kRoles.begin());
        usedIds.insert(ref.id);
    }
}

/// What the file says about the faces or edges, by their places in the shape. Null when it lacks one.
json SignaturesIn(const json& names) {
    json out = json::array();
    for (std::size_t i = 0; i < names.size(); ++i) {
        if (package::WholeNumber(names.at(i), "mapIndex", -1) != static_cast<int>(i) || !names.at(i).contains("sig")) {
            return nullptr;
        }
        out.push_back(names.at(i).at("sig"));
    }
    return out;
}

/// Finds the faces and edges of the shape, in the order that BodyRecord keeps them in.
void DescribeTopology(BodyRecord& body) {
    const auto describe = [](auto& refs, const auto& infos) {
        refs.resize(infos.size());
        for (std::size_t i = 0; i < infos.size(); ++i) {
            refs[i].currentIndex = infos[i].index;
            refs[i].info = infos[i];
        }
    };
    describe(body.faces, kernel::KernelAdapter::EnumerateFaces(body.shape));
    describe(body.edges, kernel::KernelAdapter::EnumerateEdges(body.shape));
}

bool HasCutThread(const std::vector<FeatureNode>& features) {
    return std::any_of(features.begin(), features.end(), [](const FeatureNode& f) {
        const auto modeled = f.parameters.find(param::kModeled);
        return (f.type == FeatureType::Hole || f.type == FeatureType::Thread || f.type == FeatureType::BoltedJoint) && IsActive(f) &&
               modeled != f.parameters.end() && modeled->second != 0.0;
    });
}

} // namespace

bool CanKeepBodies(const FinishedBodies& finished) {
    return std::none_of(finished.features.begin(), finished.features.end(),
                        [](const FeatureNode& f) {
                            return !f.componentFile.empty() || f.type == FeatureType::Constraint;
                        }) &&
           std::none_of(finished.bodies.begin(), finished.bodies.end(),
                        [](const BodyRecord& b) { return b.openBends != nullptr || b.molded != nullptr; });
}

std::vector<package::Entry> StoreBodies(const FinishedBodies& finished, const std::string& history) {
    if (std::all_of(finished.features.begin(), finished.features.end(),
                    [](const FeatureNode& f) { return f.type == FeatureType::ImportedBody || !IsActive(f); })) {
        return {}; // The features are the finished shapes, and storing them twice would double the file.
    }
    std::vector<package::Entry> entries(1);
    json bodies = json::array();
    for (const auto& body : finished.bodies) {
        const bool unchanged = body.stored && body.stored->of == body.shape.Impl();
        auto shape = unchanged ? kernel::Result<std::string>::Success(body.stored->brep)
                               : kernel::KernelAdapter::SerializeBrepWithoutDisplay(body.shape);
        if (!shape) {
            return {};
        }
        const std::string file = kFolder + std::to_string(bodies.size() + 1) + ".brep";
        std::set<std::string> lost = body.usedIds;
        for (const auto& f : body.faces) {
            lost.erase(f.id);
        }
        for (const auto& e : body.edges) {
            lost.erase(e.id);
        }
        const json signatures = unchanged ? json::parse(body.stored->signatures) : json::object();
        json item{{"id", body.id},
                  {"name", body.name},
                  {"file", file},
                  {"faces", ToJson(body.faces, signatures.value("faces", json()))},
                  {"edges", ToJson(body.edges, signatures.value("edges", json()))}};
        if (!lost.empty()) {
            item["lostIds"] = lost;
        }
        bodies.push_back(std::move(item));
        entries.push_back({file, std::move(shape.value)});
    }
    json shapes{{"version", kVersion}, {"history", history}, {"bodies", std::move(bodies)}};
    if (HasCutThread(finished.features)) {
        shapes["threads"] = kThreads;
    }
    entries.front() = {std::string(package::kShapesEntry), shapes.dump(1), kVersion};
    return entries;
}

std::shared_ptr<const FinishedBodies> ReadBodies(
    const package::Reader& file, const std::string& history, const DocumentState& state) {
    const auto text = file.Read(package::kShapesEntry);
    if (!text) {
        return nullptr;
    }
    try {
        const json j = json::parse(*text);
        const int version = package::WholeNumber(j.at("version"));
        if (version < 1 || version > kVersion || j.at("history").get<std::string>() != history) {
            return nullptr;
        }
        if (HasCutThread(state.features) && package::WholeNumber(j, "threads", 1) < kThreads) {
            return nullptr;
        }
        auto finished = std::make_shared<FinishedBodies>();
        finished->features = state.features;
        for (const auto& item : j.at("bodies")) {
            auto data = file.Read(item.at("file").get<std::string>());
            if (!data) {
                return nullptr;
            }
            auto shape = kernel::KernelAdapter::DeserializeBrep(*data);
            if (!shape) {
                return nullptr;
            }
            BodyRecord body;
            body.id = item.at("id").get<std::string>();
            body.name = item.at("name").get<std::string>();
            body.shape = std::move(shape.value);
            body.valid = body.shape.Impl(); // Reading it checked it.
            body.usedIds = item.value("lostIds", std::set<std::string>());
            DescribeTopology(body);
            const bool hasSignatures = version >= kWithSignatures;
            TakeNames(body.faces, item.at("faces"), hasSignatures, body.usedIds);
            TakeNames(body.edges, item.at("edges"), hasSignatures, body.usedIds);
            const auto volume = state.bodyVolumes.find(body.id);
            if (volume != state.bodyVolumes.end()) {
                body.stored = std::make_shared<const BodyRecord::Stored>(
                    BodyRecord::Stored{body.shape.Impl(), std::move(*data), volume->second,
                                       json{{"faces", SignaturesIn(item.at("faces"))}, {"edges", SignaturesIn(item.at("edges"))}}.dump()});
            }
            finished->bodies.push_back(std::move(body));
        }
        return finished;
    } catch (const std::exception&) {
        return nullptr; // The features are still there.
    }
}

} // namespace spark3d::document
