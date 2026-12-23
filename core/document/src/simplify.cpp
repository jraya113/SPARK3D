#include "spark3d/document/simplify.hpp"

#include "spark3d/document/document_session.hpp"
#include "spark3d/document/imported_body.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/kernel/envelope.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/small_holes.hpp"

#include <algorithm>
#include <utility>

namespace spark3d::document {

kernel::Result<std::set<std::string>> BodiesSeenFromOutside(const ICommandSession& session, const std::vector<std::string>& bodies) {
    using Out = kernel::Result<std::set<std::string>>;
    std::vector<kernel::Shape> shapes;
    for (const auto& body : bodies) {
        const auto shape = session.GetBodyShape(body);
        if (!shape) {
            return Out::Failure(shape.error);
        }
        shapes.push_back(shape.value);
    }
    const auto seen = kernel::SeenFromOutside(shapes);
    if (!seen) {
        return Out::Failure(seen.error);
    }
    std::set<std::string> out;
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        if (seen.value[i]) {
            out.insert(bodies[i]);
        }
    }
    return Out::Success(std::move(out));
}

std::set<std::string> LeftOut(const ICommandSession& session, const std::vector<std::string>& bodies, const std::set<std::string>& seen,
                              const SimplifyOptions& options) {
    std::set<std::string> out;
    for (const auto& body : session.ListBodies()) {
        if (std::find(bodies.begin(), bodies.end(), body.id) == bodies.end()) {
            continue;
        }
        const auto& box = body.bounds;
        const double longest = std::max({box.max.x - box.min.x, box.max.y - box.min.y, box.max.z - box.min.z});
        if ((options.withoutHiddenParts && !seen.contains(body.id)) || longest < options.smallestPart) {
            out.insert(body.id);
        }
    }
    return out;
}

kernel::Result<SimplifiedModel> Simplify(const ICommandSession& session, const std::vector<std::string>& bodies,
                                         const std::set<std::string>& leftOut, const SimplifyOptions& options) {
    using Out = kernel::Result<SimplifiedModel>;
    SimplifiedModel out;
    std::vector<std::pair<std::string, kernel::Shape>> shapes;
    for (const auto& body : session.ListBodies()) {
        if (std::find(bodies.begin(), bodies.end(), body.id) == bodies.end()) {
            continue;
        }
        out.facesBefore += static_cast<int>(body.faceCount);
        if (leftOut.contains(body.id)) {
            continue;
        }
        const auto shape = session.GetBodyShape(body.id);
        if (!shape) {
            return Out::Failure(shape.error);
        }
        kernel::Shape simple = shape.value;
        if (!kernel::IsMesh(simple)) { // Triangles have neither holes nor voids that can be told apart.
            if (options.withoutVoids) {
                if (const auto filled = kernel::FillVoids(simple)) {
                    simple = filled.value.shape;
                    out.voids += filled.value.voids;
                }
            }
            if (options.largestHole > 0.0) {
                if (const auto filled = kernel::FillSmallHoles(simple, options.largestHole)) {
                    simple = filled.value.shape;
                    out.holes += filled.value.holes;
                }
            }
        }
        shapes.emplace_back(body.name.empty() ? body.id : body.name, std::move(simple));
    }
    if (shapes.empty()) {
        return Out::Failure("Nothing is left. Leave out less");
    }
    out.bodies = static_cast<int>(shapes.size());
    if (options.asOneBody && shapes.size() > 1) {
        std::vector<kernel::Shape> all;
        for (const auto& [name, shape] : shapes) {
            all.push_back(shape);
        }
        if (auto joined = kernel::JoinShapes(all)) {
            if (options.withoutVoids) { // Between parts that closed a space together
                if (const auto filled = kernel::FillVoids(joined.value)) {
                    joined.value = filled.value.shape;
                    out.voids += filled.value.voids;
                }
            }
            shapes = {{"Simplified", joined.value}};
        } else {
            out.note = joined.error + ", so each part is a body of its own.";
        }
    }
    std::vector<FeatureNode> features;
    for (const auto& [name, shape] : shapes) {
        auto feature = MakeImportedBody(name, shape);
        if (!feature) {
            return Out::Failure(feature.error);
        }
        features.push_back(std::move(feature.value));
    }
    out.part = DocumentOf(std::move(features));
    SetUnit(out.part, UnitOf(session));
    DocumentSession check;
    if (const auto opened = check.LoadState(out.part); !opened.ok) {
        return Out::Failure(opened.error);
    }
    for (const auto& body : check.ListBodies()) {
        out.faces += static_cast<int>(body.faceCount);
    }
    return Out::Success(std::move(out));
}

} // namespace spark3d::document
