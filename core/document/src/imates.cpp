#include "spark3d/document/imates.hpp"

#include "spark3d/document/component.hpp"
#include "spark3d/document/constraint_items.hpp"
#include "spark3d/document/feature_params.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <set>
#include <utility>

namespace spark3d::document {

namespace {

using json = nlohmann::json;

std::string Lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

/// An iMate of a placed part.
struct Placed {
    std::string file;
    std::string bodyId;
    std::string itemId; // In the assembly
    IMate mate;
    bool isTaken = false;
};

/// The ID that a place of the part has in the assembly.
std::string InAssembly(const std::string& bodyId, const std::string& itemId) {
    const bool isEdge = itemId.find("/edge/") != std::string::npos;
    if (isEdge || itemId.find("/face/") != std::string::npos) {
        return bodyId + (isEdge ? "/edge/" : "/face/") + itemId;
    }
    return PartDatumId(bodyId, itemId);
}

} // namespace

bool CanBeIMate(ConstraintKind kind) {
    return (kind >= ConstraintKind::Mate && kind <= ConstraintKind::Insert) || assembly::IsJoint(kind);
}

std::vector<IMate> ReadIMates(const std::map<std::string, std::string>& records) {
    std::vector<IMate> out;
    const auto record = records.find(std::string(kIMatesRecord));
    if (record == records.end()) {
        return out;
    }
    const auto all = json::parse(record->second, nullptr, false);
    if (!all.is_array()) {
        return out;
    }
    const auto text = [](const json& j, const char* key) {
        const auto it = j.find(key);
        return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
    };
    const auto number = [](const json& j, const char* key) {
        const auto it = j.find(key);
        const double value = it != j.end() && it->is_number() ? it->get<double>() : 0.0;
        return std::isfinite(value) ? value : 0.0;
    };
    for (const auto& j : all) {
        if (!j.is_object()) {
            continue;
        }
        IMate mate;
        mate.name = text(j, "name");
        mate.itemId = text(j, "item");
        const double kind = number(j, "kind");
        if (mate.name.empty() || mate.itemId.empty() || kind < 0.0 || kind > static_cast<double>(ConstraintKind::Symmetry)) {
            continue;
        }
        mate.kind = static_cast<ConstraintKind>(static_cast<int>(kind));
        mate.offset = number(j, "offset");
        mate.angleDeg = number(j, "angle");
        mate.flipped = number(j, "flipped") != 0.0;
        if (CanBeIMate(mate.kind)) {
            out.push_back(std::move(mate));
        }
    }
    return out;
}

std::vector<IMate> ReadIMates(const ICommandSession& session) {
    return ReadIMates({{std::string(kIMatesRecord), session.Record(kIMatesRecord)}});
}

CommandResult WriteIMates(ICommandSession& session, const std::vector<IMate>& all) {
    std::set<std::string> names;
    json out = json::array();
    for (const auto& mate : all) {
        if (mate.name.empty()) {
            return CommandResult::Failure("IMates", "An iMate needs a name");
        }
        if (!names.insert(Lower(mate.name)).second) {
            return CommandResult::Failure("IMates", "There is an iMate with the name '" + mate.name + "' already");
        }
        if (!CanBeIMate(mate.kind)) {
            return CommandResult::Failure("IMates", "An iMate cannot be of this kind");
        }
        out.push_back({{"name", mate.name}, {"kind", static_cast<int>(mate.kind)}, {"item", mate.itemId}, {"offset", mate.offset}, {"angle", mate.angleDeg}, {"flipped", mate.flipped ? 1 : 0}});
    }
    // Places that are gone can stay, but a new one has to be there.
    const auto before = ReadIMates(session);
    for (const auto& mate : all) {
        if (std::find(before.begin(), before.end(), mate) != before.end()) {
            continue;
        }
        if (const auto place = FindHeldItem(session, BodyOfItem(mate.itemId), mate.itemId, assembly::IsJoint(mate.kind)); !place) {
            return CommandResult::Failure("IMates", place.error);
        }
    }
    return session.SetRecord(kIMatesRecord, all.empty() ? std::string() : out.dump(-1, ' ', false, json::error_handler_t::replace));
}

std::vector<std::string> ConnectIMates(ICommandSession& session, std::string_view bodyId) {
    std::vector<Placed> all;
    std::set<std::string> held; // Places that a constraint or joint uses already
    for (const auto& f : session.ListFeatures()) {
        if (f.type == FeatureType::Constraint) {
            held.insert({f.targetFaceId, f.toolFaceId});
        }
        if (f.type != FeatureType::Component || !f.component || !IsActive(f)) {
            continue;
        }
        for (auto& mate : ReadIMates(f.component->records)) {
            const std::string item = InAssembly(f.outputBodyId, mate.itemId);
            all.push_back({f.componentFile, f.outputBodyId, item, std::move(mate), false});
        }
    }
    for (auto& each : all) {
        each.isTaken = held.contains(each.itemId);
    }
    std::vector<std::string> done;
    for (auto& mine : all) {
        if (mine.isTaken || (!bodyId.empty() && mine.bodyId != bodyId)) {
            continue;
        }
        for (auto& other : all) {
            if (mine.isTaken || other.isTaken || other.file == mine.file || other.mate.kind != mine.mate.kind ||
                Lower(other.mate.name) != Lower(mine.mate.name)) {
                continue;
            }
            FeatureNode f;
            f.type = FeatureType::Constraint;
            f.name = mine.mate.name;
            f.toolBodyId = other.bodyId;
            f.toolFaceId = other.itemId;
            f.targetBodyId = mine.bodyId;
            f.targetFaceId = mine.itemId;
            f.parameters = {{param::kKind, static_cast<double>(mine.mate.kind)},
                            {param::kOffset, mine.mate.offset + other.mate.offset},
                            {param::kAngleDeg, mine.mate.angleDeg + other.mate.angleDeg},
                            {param::kFlipped, mine.mate.flipped != other.mate.flipped ? 1.0 : 0.0}};
            if (session.AddFeature(f).ok) {
                mine.isTaken = other.isTaken = true;
                done.push_back(mine.mate.name);
            }
        }
    }
    return done;
}

} // namespace spark3d::document
