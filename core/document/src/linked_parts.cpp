#include "spark3d/document/linked_parts.hpp"

#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"

#include <algorithm>
#include <utility>

namespace spark3d::document {

namespace {

using Out = kernel::Result<DocumentState>;

Out StateWith(const std::vector<FeatureNode>& features, LengthUnit unit) {
    DocumentSession session;
    if (const auto added = session.AddFeatures(features); !added.ok) {
        return Out::Failure(added.error);
    }
    for (const auto& f : session.ListFeatures()) {
        if (!f.error.empty()) {
            return Out::Failure(f.name + ": " + f.error);
        }
    }
    auto state = session.ExportState();
    SetUnit(state, unit);
    return Out::Success(std::move(state));
}

} // namespace

kernel::Result<DocumentState> MakeLinkedPart(const std::shared_ptr<const ComponentPart>& source, const LinkedPart& wanted, LengthUnit unit) {
    if (!source || !IsUsable(*source)) {
        return Out::Failure(source ? source->error : "There is no part to take the bodies from");
    }
    std::vector<FeatureNode> features;
    const auto start = [&](FeatureType type, const std::string& what) {
        FeatureNode f;
        f.type = type;
        f.name = source->name + " " + what;
        f.componentFile = source->file;
        f.componentConfiguration = source->configuration;
        f.component = source;
        return f;
    };
    if (!wanted.parameters.empty()) {
        auto f = start(FeatureType::DerivedParameters, "Parameters");
        for (const auto& name : wanted.parameters) {
            if (!source->parameters.contains(name)) {
                return Out::Failure(source->name + " has no parameter " + name);
            }
            f.derivedParameters[name] = name;
        }
        features.push_back(std::move(f));
    }
    const auto take = [&](const auto& items, const std::vector<std::string>& ids, FeatureType type) {
        return std::all_of(ids.begin(), ids.end(), [&](const std::string& id) {
            const auto item = std::find_if(items.begin(), items.end(), [&](const auto& each) { return each.id == id; });
            if (item == items.end()) {
                return false;
            }
            auto f = start(type, item->name.empty() ? id : item->name);
            f.sourceId = id;
            features.push_back(std::move(f));
            return true;
        });
    };
    if (!take(source->sketches, wanted.sketchIds, FeatureType::Sketch) || !take(source->bodies, wanted.bodyIds, FeatureType::Derive)) {
        return Out::Failure(source->name + " was changed and no longer has everything that was chosen");
    }
    if (features.empty()) {
        return Out::Failure("Choose what the part gets");
    }
    return StateWith(features, unit);
}

kernel::Result<DocumentState> AssembleInPlace(const std::vector<std::shared_ptr<const ComponentPart>>& parts, LengthUnit unit) {
    std::vector<FeatureNode> features;
    for (const auto& part : parts) {
        FeatureNode f;
        f.type = FeatureType::Component;
        f.name = part->name + ":1";
        f.componentFile = part->file;
        f.component = part;
        f.parameters[param::kGrounded] = 1.0;
        features.push_back(std::move(f));
    }
    if (features.empty()) {
        return Out::Failure("There are no parts for the assembly");
    }
    return StateWith(features, unit);
}

} // namespace spark3d::document
