#include "spark3d/document/body_to_part.hpp"

#include "spark3d/document/component.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/imported_body.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/document/route_lines.hpp"
#include "spark3d/kernel/mesh_shape.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <set>

namespace spark3d::document {

namespace {

/// The features that work on this body, and those that they need.
std::set<std::string> FeaturesOf(const std::vector<FeatureNode>& features, const std::string& bodyId) {
    std::set<std::string> bodies{bodyId};
    std::set<std::string> ids;
    const auto needs = [](const std::string& id, std::set<std::string>& into) { return !id.empty() && into.insert(id).second; };
    for (bool grows = true; grows;) {
        grows = false;
        for (const auto& f : features) {
            if (!bodies.contains(f.outputBodyId) && !bodies.contains(f.targetBodyId) && !ids.contains(f.id)) {
                continue;
            }
            grows = ids.insert(f.id).second || grows;
            grows = needs(f.outputBodyId, bodies) || grows;
            grows = needs(f.targetBodyId, bodies) || grows;
            grows = needs(f.toolBodyId, bodies) || grows;
            for (const auto& id : f.toolBodyIds) {
                grows = needs(id, bodies) || grows;
            }
            if (f.type == FeatureType::ConnectFaces) {
                for (const auto& id : f.targetFaceIds) {
                    grows = needs(BodyOfItem(id), bodies) || grows;
                }
            }
            grows = needs(f.referenceFeatureId, ids) || grows;
            for (const auto& id : f.referenceFeatureIds) {
                grows = needs(id, ids) || grows;
            }
            if (f.space) {
                for (const auto& point : f.space->points) {
                    grows = (point.anchor && needs(point.anchor->bodyId, bodies)) || grows;
                }
            }
            if (f.sketch) {
                for (const auto& curve : f.sketch->curves) {
                    grows = needs(curve.sourceBodyId, bodies) || grows;
                    grows = (curve.sourceBodyId.empty() && needs(curve.sourceEdgeId, ids)) || grows; // A work feature
                }
                for (const auto& point : f.sketch->points) {
                    grows = needs(point.source, ids) || grows;
                }
            }
        }
    }
    return ids;
}

/// The features with these IDs, or all others.
DocumentState Only(const DocumentState& whole, const std::set<std::string>& ids, bool isWanted) {
    DocumentState out;
    out.parameterExpressions = whole.parameterExpressions;
    out.nextFeatureNum = whole.nextFeatureNum;
    out.nextBodyNum = whole.nextBodyNum;
    std::copy_if(whole.features.begin(), whole.features.end(), std::back_inserter(out.features),
                 [&](const auto& f) { return ids.contains(f.id) == isWanted; });
    return out;
}

/// Opens the document when all of its features work.
bool Opens(DocumentSession& session, const DocumentState& state) {
    if (!session.LoadState(state).ok) {
        return false;
    }
    const auto features = session.ListFeatures();
    return std::all_of(features.begin(), features.end(), [](const auto& f) { return f.error.empty(); });
}

std::set<std::string> BodyIds(const ICommandSession& session) {
    std::set<std::string> ids;
    for (const auto& body : session.ListBodies()) {
        ids.insert(body.id);
    }
    return ids;
}

} // namespace

kernel::Result<BodyAsPart> PartFromBody(const ICommandSession& session, std::string_view bodyId) {
    using Out = kernel::Result<BodyAsPart>;
    const std::string id(bodyId);
    const auto shape = session.GetBodyShape(bodyId);
    if (!shape) {
        return Out::Failure(shape.error);
    }
    const auto features = session.ListFeatures();
    if (ComponentOfBody(features, bodyId).component) {
        return Out::Failure("This is a part already");
    }
    const auto unit = UnitOf(session);

    BodyAsPart out;
    const auto whole = session.ExportState();
    const auto ids = FeaturesOf(whole.features, id);
    const bool canMove = std::none_of(whole.features.begin(), whole.features.end(), [&](const auto& f) {
        return ids.contains(f.id) && (f.type == FeatureType::Component || f.type == FeatureType::Constraint);
    });
    DocumentSession part;
    DocumentSession rest;
    auto others = BodyIds(session);
    others.erase(id);
    if (canMove && Opens(part, Only(whole, ids, true)) && BodyIds(part) == std::set<std::string>{id} &&
        Opens(rest, Only(whole, ids, false)) && BodyIds(rest) == others) {
        const auto before = session.GetBodyVolume(bodyId);
        const auto after = part.GetBodyVolume(bodyId);
        if (before && after && std::abs(before.value - after.value) <= 1.0e-6 * std::max(1.0, std::abs(before.value))) {
            // The part only keeps the parameters that it uses. One can need another.
            for (bool removed = true; removed;) {
                removed = false;
                for (const auto& p : part.ListGlobalParameters()) {
                    removed = part.RemoveGlobalParameter(p.name).ok || removed;
                }
            }
            out.part = part.ExportState();
            out.movedFeatureIds = {ids.begin(), ids.end()};
            SetUnit(out.part, unit);
            return Out::Success(std::move(out));
        }
    }

    auto copy = MakeImportedBody(id, shape.value);
    if (!copy) {
        return Out::Failure(copy.error);
    }
    DocumentSession solid;
    if (const auto added = solid.AddFeature(copy.value); !added.ok) {
        return Out::Failure(added.error);
    }
    out.part = solid.ExportState();
    SetUnit(out.part, unit);
    return Out::Success(std::move(out));
}

} // namespace spark3d::document
