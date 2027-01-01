#include "spark3d/trade/builders.hpp"

#include "answers.hpp"
#include "spark3d/document/body_materials.hpp"
#include "spark3d/document/browser_notes.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/materials/material_library.hpp"
#include "vectors.hpp"

#include <algorithm>
#include <exception>
#include <map>
#include <set>
#include <utility>

namespace spark3d::trade {

namespace {

using document::FeatureNode;

struct Builder {
    const char* id;
    Design (*plan)(const Answers&, const ICommandSession&);
};
constexpr std::array kBuilders{
    Builder{"cabinet.box", Cabinet},        Builder{"cabinet.kitchen", Kitchen},   Builder{"gridfinity.bin", GridBin},
    Builder{"gridfinity.baseplate", GridBaseplate}, Builder{"bricks.brick", Brick}, Builder{"bricks.model", BrickModel},
    Builder{"fans.guard", FanGuard},        Builder{"fans.opening", FanOpening},   Builder{"fans.wheel", FanWheel},
    Builder{"steel.base_plate", BasePlate}, Builder{"steel.end_plates", EndPlates}, Builder{"steel.fin_plate", FinPlate}};

const Builder* FindBuilder(std::string_view id) {
    const auto found = std::find_if(kBuilders.begin(), kBuilders.end(), [&](const auto& builder) { return id == builder.id; });
    return found == kBuilders.end() ? nullptr : &*found;
}

/// Beside what is there, with a gap
Vec3 FreePlace(const ICommandSession& session) {
    constexpr double kGap = 50.0;
    const auto bodies = session.ListBodies();
    if (bodies.empty()) {
        return {};
    }
    double end = bodies.front().bounds.max.x;
    for (const auto& body : bodies) {
        end = std::max(end, body.bounds.max.x);
    }
    return {end + kGap, 0.0, 0.0};
}

/// Names, colors and a folder in the browser, and the materials
void Describe(const Design& design, ICommandSession& session, const std::vector<std::vector<std::string>>& bodies, std::size_t featuresBefore) {
    auto notes = document::ReadBrowserNotes(session);
    std::map<std::string, std::vector<std::string>> byMaterial;
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        const auto& part = design.parts[design.placed[i].part];
        for (const auto& body : bodies[i]) {
            notes.bodyNames[body] = design.placed[i].name;
            notes.bodyColors[body] = part.color;
            if (!part.material.empty()) {
                byMaterial[part.material].push_back(body);
            }
        }
    }
    std::vector<std::string> made;
    const auto features = session.ListFeatures();
    for (std::size_t i = featuresBefore; i < features.size(); ++i) {
        made.push_back(features[i].id);
    }
    document::AddFolder(notes, design.name, made);
    const auto check = [](const document::CommandResult& result) {
        if (!result.ok) {
            throw TradeError(result.error);
        }
    };
    check(document::StoreBrowserNotes(session, notes));
    for (const auto& [material, ids] : byMaterial) {
        check(document::SetBodyMaterials(session, ids, material));
    }
}

} // namespace

std::vector<std::string> BuilderIds() {
    std::vector<std::string> ids;
    for (const auto& builder : kBuilders) {
        ids.emplace_back(builder.id);
    }
    return ids;
}

bool HasBuilder(std::string_view id) {
    return FindBuilder(id) != nullptr;
}

kernel::Result<Design> Plan(std::string_view builder, const std::string& answers, const ICommandSession& session) {
    using Out = kernel::Result<Design>;
    const auto* found = FindBuilder(builder);
    if (!found) {
        return Out::Failure("Spark Designer has no builder \"" + std::string(builder) + "\"");
    }
    try {
        return Out::Success(found->plan(Answers(answers), session));
    } catch (const std::exception& problem) { // A TradeError, or one of the JSON
        return Out::Failure(problem.what());
    }
}

kernel::Result<bool> BuildInPart(const Design& design, ICommandSession& session, const ShouldStop& stop) {
    using Out = kernel::Result<bool>;
    try {
        const std::size_t before = session.ListFeatures().size();
        const Vec3 free = design.isInPlace ? Vec3{} : FreePlace(session);
        std::vector<std::vector<std::string>> bodies;
        std::vector<std::string> all;
        for (const auto& placed : design.placed) {
            if (stop && stop()) {
                return Out::Failure("Stopped");
            }
            auto place = placed.place;
            place.origin = place.origin + free;
            PartMaker maker(session, place);
            design.parts[placed.part].make(maker);
            bodies.push_back(maker.Bodies());
            all.insert(all.end(), maker.Bodies().begin(), maker.Bodies().end());
        }
        if (design.change) {
            PartMaker maker(session);
            design.change(maker, all);
        }
        Describe(design, session, bodies, before);
        return Out::Success(true);
    } catch (const TradeError& problem) {
        return Out::Failure(problem.what());
    }
}

kernel::Result<document::DocumentState> BuildAlone(const Part& part) {
    using Out = kernel::Result<document::DocumentState>;
    document::DocumentSession session;
    try {
        PartMaker maker(session);
        part.make(maker);
    } catch (const TradeError& problem) {
        return Out::Failure(part.name + ": " + problem.what());
    }
    auto state = session.ExportState();
    if (const auto* material = materials::Find(part.material)) {
        state.properties["material"] = material->name;
        state.properties["materialData"] = materials::WriteCsv(std::vector<materials::Material>{*material});
        if (!part.appearance.empty()) {
            state.properties[document::kAppearanceColumn] = part.appearance;
        }
    }
    return Out::Success(std::move(state));
}

document::CommandResult PlaceParts(const Design& design, const std::vector<std::string>& files, document::ComponentLibrary& library,
                                   ICommandSession& session) {
    const auto failure = [&design](std::string why) { return document::CommandResult::Failure(design.name, std::move(why)); };
    if (files.size() != design.parts.size()) {
        return failure("Each part needs a file");
    }
    if (design.isInPlace || design.change) {
        return failure("This works on a part, not in an assembly");
    }
    const Vec3 free = FreePlace(session);
    std::set<std::string> names;
    for (const auto& feature : session.ListFeatures()) {
        names.insert(feature.name);
    }
    std::vector<FeatureNode> components;
    for (const auto& placed : design.placed) {
        FeatureNode component;
        component.type = document::FeatureType::Component;
        component.componentFile = files[placed.part];
        component.component = library.Load(component.componentFile);
        if (!document::IsUsable(*component.component)) {
            return failure(component.component->error);
        }
        for (int number = 1; component.name.empty() || !names.insert(component.name).second; ++number) {
            component.name = placed.name + ":" + std::to_string(number);
        }
        component.plane = placed.place;
        component.plane.origin = component.plane.origin + free;
        component.parameters[document::param::kGrounded] = 1.0;
        components.push_back(std::move(component));
    }
    const std::size_t before = session.ListFeatures().size();
    const auto changed = session.Copy(); // So that placing and coloring them are one step to undo
    auto done = changed->AddFeatures(components);
    if (done.ok) {
        auto notes = document::ReadBrowserNotes(*changed);
        const auto features = changed->ListFeatures();
        for (std::size_t i = 0; i < design.placed.size(); ++i) {
            notes.bodyColors[features.at(before + i).outputBodyId] = design.parts[design.placed[i].part].color;
        }
        done = document::StoreBrowserNotes(*changed, notes);
    }
    if (done.ok) {
        done = session.Adopt(design.name, *changed);
    }
    return done;
}

} // namespace spark3d::trade
