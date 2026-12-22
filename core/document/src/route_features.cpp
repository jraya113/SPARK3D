#include "route_features.hpp"

#include "feature_support.hpp"
#include "spark3d/document/sketch_data.hpp"
#include "spark3d/generators/harness_plan.hpp"

#include <functional>
#include <limits>
#include <map>
#include <sstream>
#include <utility>

namespace spark3d::document {

namespace {

using namespace support;
using generators::FrameLine;
using Lines = kernel::Result<std::vector<FrameLine>>;

/// 20 or 21.3
std::string Short(double value) {
    std::ostringstream out;
    out << std::round(value * 100.0) / 100.0;
    return out.str();
}

Outcome Pipe(const FeatureNode& f, const FeatureContext& context) {
    const auto choice = PipeOf(f);
    if (!choice) {
        return Fail(choice.error);
    }
    const auto lines = RouteLines(f, SourceOf(context));
    if (!lines) {
        return Fail(lines.error);
    }
    const auto route = generators::MakePipe(lines.value, choice.value.spec);
    if (!route) {
        return Fail(route.error);
    }
    FeatureOutcome outcome;
    for (std::size_t i = 0; i < route.value.parts.size(); ++i) {
        const auto& part = route.value.parts[i];
        std::string name;
        switch (part.kind) {
        case generators::PipePart::Kind::Tube: name = "Tube " + choice.value.name; break;
        case generators::PipePart::Kind::Pipe: name = "Pipe " + choice.value.name; break;
        case generators::PipePart::Kind::Elbow: name = "Elbow " + Short(part.angle) + " deg " + choice.value.name; break;
        case generators::PipePart::Kind::Flange: name = "Flange " + choice.value.name + " PN 16"; break;
        }
        if (i == 0) {
            outcome.shape = part.shape;
            outcome.bodyName = name;
        } else {
            outcome.others.push_back({f.outputBodyId + ".p" + std::to_string(i + 1), name, part.shape, std::nullopt});
        }
    }
    return Outcome::Success(std::move(outcome));
}

const generators::PlanConnector* ConnectorAt(const generators::HarnessPlan& plan, int end) {
    const auto it = std::find_if(plan.connectors.begin(), plan.connectors.end(), [&](const auto& c) { return c.end == end; });
    return it == plan.connectors.end() ? nullptr : &*it;
}

Outcome Harness(const FeatureNode& f, const FeatureContext& context) {
    const auto lines = RouteLines(f, SourceOf(context));
    if (!lines) {
        return Fail(lines.error);
    }
    if (f.harness) { // Its messages use the names of the plan.
        if (const auto problem = generators::ProblemOf(*f.harness, static_cast<int>(generators::HarnessEnds(lines.value).size()))) {
            return Fail(*problem);
        }
    }
    const auto harness = generators::MakeHarness(lines.value, HarnessOf(f));
    if (!harness) {
        return Fail(harness.error);
    }
    FeatureOutcome outcome;
    outcome.shape = harness.value.shape;
    if (!harness.value.connectors.empty()) {
        outcome.bodyName = "Cable";
    }
    for (const auto& connector : harness.value.connectors) {
        std::string name = generators::ConnectorName(connector.spec);
        if (const auto* planned = f.harness ? ConnectorAt(*f.harness, connector.end) : nullptr) {
            name = planned->name + " " + (planned->part.empty() ? name : planned->part);
        }
        outcome.others.push_back({f.outputBodyId + ".c" + std::to_string(connector.end + 1), name, connector.shape, std::nullopt});
    }
    return Outcome::Success(std::move(outcome));
}

using PortResult = kernel::Result<generators::RoutePort>;

/// Radius of the bends, for a cable as if all of its wires ran through every branch.
double BendRadiusOf(const FeatureNode& f) {
    if (f.type == FeatureType::Pipe) {
        const auto choice = PipeOf(f);
        return choice ? choice.value.spec.bendRadius : 0.0;
    }
    const auto spec = HarnessOf(f);
    std::vector<double> diameters;
    for (const auto& wire : spec.wires) {
        diameters.push_back(generators::WireDiameter(wire.area));
    }
    return std::max(0.51, spec.bendFactor) * (generators::BundleDiameter(diameters) + 2.0 * spec.sleeve);
}

/// Adds the lines to the places that the feature connects.
Lines Connected(const FeatureNode& f, const RouteSource& source, std::vector<FrameLine> middle) {
    if (f.targetFaceIds.empty() || (f.type != FeatureType::Pipe && f.type != FeatureType::Harness)) {
        return Lines::Success(std::move(middle));
    }
    std::vector<generators::RoutePort> ports;
    for (const auto& id : f.targetFaceIds) {
        auto port = source.port(id);
        if (!port) {
            return Lines::Failure(port.error);
        }
        port.value.at = port.value.at - port.value.out * Get(f, param::kInsertion, 0.0);
        ports.push_back(port.value);
    }
    generators::PortRouteSpec spec;
    spec.style = GetInt(f, param::kRouteStyle, 0) == static_cast<int>(generators::RouteStyle::Direct)
                     ? generators::RouteStyle::Direct
                     : generators::RouteStyle::AlongAxes;
    spec.straight = Get(f, param::kStraightEnd, 0.0);
    if (spec.straight > 0.0) {
        spec.straight += Get(f, param::kInsertion, 0.0); // Counts from the outside of the part.
    }
    spec.bendRadius = BendRadiusOf(f);
    if (f.type == FeatureType::Harness) {
        const auto harness = HarnessOf(f);
        if (std::ranges::any_of(harness.connectors, [](auto kind) { return kind != generators::ConnectorKind::None; })) {
            spec.least = generators::ConnectorLength(harness.pitch);
        }
    }
    return generators::ConnectPorts(ports, middle, spec);
}

} // namespace

std::string BodyOfItem(const std::string& itemId) {
    return itemId.substr(0, itemId.find('/'));
}

PortResult PortOf(const std::string& itemId, const std::vector<FaceRef>& faces, const std::vector<EdgeRef>& edges) {
    for (const auto& face : faces) {
        if (face.id == itemId) {
            return face.info.surfaceType == kernel::FaceSurfaceType::Plane
                       ? PortResult::Success({face.info.centroid, UnitOr(face.info.normal, {0, 0, 1})})
                       : PortResult::Failure("A route starts at a flat face or at the round edge of an opening");
        }
    }
    const auto found = std::find_if(edges.begin(), edges.end(), [&](const EdgeRef& e) { return e.id == itemId; });
    if (found == edges.end()) {
        return PortResult::Failure("The place '" + itemId + "' that the route connects is gone");
    }
    const auto& edge = found->info;
    if (edge.curveType != kernel::EdgeCurveType::Circle) {
        return PortResult::Failure("A route starts at a flat face or at the round edge of an opening");
    }
    const Vec3 axis = UnitOr(edge.axis, {0, 0, 1});
    // The flat face around the opening says which way is out.
    const FaceRef* around = nullptr;
    double nearest = std::numeric_limits<double>::max();
    Vec3 middle{};
    for (const auto& face : faces) {
        middle = middle + face.info.centroid * (1.0 / static_cast<double>(faces.size()));
        const double distance = Length(face.info.centroid - edge.center);
        if (face.info.surfaceType == kernel::FaceSurfaceType::Plane && Length(Cross(face.info.normal, axis)) < 1.0e-6 &&
            std::abs(Dot(face.info.centroid - edge.center, axis)) < 1.0e-3 && distance < nearest) {
            around = &face;
            nearest = distance;
        }
    }
    const double side = around ? Dot(around->info.normal, axis) : Dot(edge.center - middle, axis);
    return PortResult::Success({edge.center, side < 0.0 ? axis * -1.0 : axis});
}

RouteSource SourceOf(const FeatureContext& context) {
    return {[&context](const std::string& id) { return FindActive(id, context, FeatureType::Sketch); },
            [&context](const std::string& bodyId, const std::string& edgeId) -> std::optional<kernel::EdgeInfo> {
                const BodyView body = context.findBody(bodyId);
                if (body.shape && body.edges) {
                    for (const auto& edge : *body.edges) {
                        if (edge.id == edgeId) {
                            return edge.info;
                        }
                    }
                }
                return std::nullopt;
            },
            [&context](const std::string& id) {
                const std::string bodyId = BodyOfItem(id);
                const BodyView body = context.findBody(bodyId);
                return body.shape && body.faces && body.edges ? PortOf(id, *body.faces, *body.edges)
                                                              : PortResult::Failure(BodyMissing(bodyId));
            }};
}

Lines RouteLines(const FeatureNode& f, const RouteSource& source) {
    std::vector<FrameLine> lines;
    for (const auto& id : f.referenceFeatureIds) {
        const auto* sketch = source.sketch(id);
        if (!sketch || !sketch->sketch) {
            return Lines::Failure(SketchMissing(id));
        }
        const auto& plane = sketch->plane;
        for (const auto& curve : sketch->sketch->curves) {
            if (curve.construction) {
                continue;
            }
            const auto geometry = GeometryOf(*sketch->sketch, curve);
            const auto at = [&](std::size_t i) { return InSpace(plane, geometry.points.at(i)); };
            if (curve.kind == kernel::SketchCurveKind::Line) {
                lines.push_back({at(0), at(1), plane.normal});
            } else if (curve.kind == kernel::SketchCurveKind::Arc) {
                lines.push_back({at(1), at(2), plane.normal, true, at(0), plane.normal});
            } else {
                return Lines::Failure("Only lines and arcs can be followed. Make other curves construction lines");
            }
        }
    }
    for (const auto& id : f.targetEdgeIds) {
        const auto edge = source.edge(f.toolBodyId, id);
        if (!edge) {
            return Lines::Failure("Edge not found: '" + id + "'");
        }
        if (edge->curveType == kernel::EdgeCurveType::Line) {
            lines.push_back({edge->start, edge->end});
        } else if (edge->curveType == kernel::EdgeCurveType::Circle && !edge->closed) {
            lines.push_back({edge->start, edge->end, edge->axis, true, edge->center, edge->axis});
        } else {
            return Lines::Failure("Only straight edges and arcs can be followed");
        }
    }
    return Connected(f, source, std::move(lines));
}

Lines RouteLines(const FeatureNode& f, const ICommandSession& session) {
    std::map<std::string, FeatureNode> sketches;
    for (const auto& id : f.referenceFeatureIds) {
        if (const auto sketch = session.GetFeature(id); sketch && sketch->type == FeatureType::Sketch) {
            sketches.emplace(id, *sketch);
        }
    }
    const auto edges = f.targetEdgeIds.empty() ? std::vector<EdgeRef>{} : session.ListEdges(f.toolBodyId);
    return RouteLines(f, RouteSource{[&](const std::string& id) {
                                         const auto it = sketches.find(id);
                                         return it == sketches.end() ? nullptr : &it->second;
                                     },
                                     [&](const std::string&, const std::string& id) -> std::optional<kernel::EdgeInfo> {
                                         for (const auto& edge : edges) {
                                             if (edge.id == id) {
                                                 return edge.info;
                                             }
                                         }
                                         return std::nullopt;
                                     },
                                     [&](const std::string& id) {
                                         const std::string bodyId = BodyOfItem(id);
                                         return PortOf(id, session.ListFaces(bodyId), session.ListEdges(bodyId));
                                     }});
}

kernel::Result<PipeChoice> PipeOf(const FeatureNode& f) {
    using Out = kernel::Result<PipeChoice>;
    PipeChoice choice;
    auto& spec = choice.spec;
    const int kind = GetInt(f, param::kKind, static_cast<int>(PipeKind::Tube));
    if (kind == static_cast<int>(PipeKind::Tube)) {
        spec.outer = Get(f, param::kOuterDiameter, spec.outer);
        spec.wall = Get(f, param::kThickness, spec.wall);
        spec.bendRadius = Get(f, param::kRadius, spec.bendRadius);
        choice.name = Short(spec.outer) + "x" + Short(spec.wall);
        return Out::Success(std::move(choice));
    }
    if (kind != static_cast<int>(PipeKind::En) && kind != static_cast<int>(PipeKind::Asme)) {
        return Out::Failure("Unknown kind of pipe");
    }
    const auto& sizes = generators::PipeSizes(
        kind == static_cast<int>(PipeKind::En) ? generators::PipeStandard::En10220 : generators::PipeStandard::AsmeSch40);
    const int index = GetInt(f, param::kSize, 0);
    if (index < 0 || index >= static_cast<int>(sizes.size())) {
        return Out::Failure("This kind of pipe has no such size");
    }
    const auto& size = sizes[static_cast<std::size_t>(index)];
    spec = {size.outer, size.wall, size.elbow, true, {}};
    if (GetInt(f, param::kFlanges, 0) != 0) {
        spec.flange = size.flange;
    }
    choice.name = size.name;
    return Out::Success(std::move(choice));
}

generators::HarnessSpec HarnessOf(const FeatureNode& f) {
    generators::HarnessSpec spec;
    spec.sleeve = Get(f, param::kThickness, spec.sleeve);
    spec.bendFactor = Get(f, param::kFactor, spec.bendFactor);
    spec.slack = Get(f, param::kSlack, spec.slack);
    spec.pitch = Get(f, param::kPitch, spec.pitch);
    if (f.harness) {
        generators::UsePlan(*f.harness, spec);
        return spec;
    }
    const int count = std::clamp(GetInt(f, param::kCount, 1), 1, param::kMostWires);
    for (int i = 0; i < count; ++i) {
        spec.wires.push_back({GetInt(f, param::kWireFrom[i], 0), GetInt(f, param::kWireTo[i], 1),
                              Get(f, param::kWireArea[i], 0.5)});
    }
    for (const char* const name : param::kConnector) {
        const int kind = GetInt(f, name, 0);
        spec.connectors.push_back(kind > 0 && kind < generators::kConnectorKinds
                                      ? static_cast<generators::ConnectorKind>(kind)
                                      : generators::ConnectorKind::None);
    }
    return spec;
}

Outcome EvaluateRoute(const FeatureNode& f, const FeatureContext& context) {
    switch (f.type) {
    case FeatureType::Pipe: return Pipe(f, context);
    case FeatureType::Harness: return Harness(f, context);
    default: return Fail("Not a route");
    }
}

} // namespace spark3d::document
