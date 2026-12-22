#include "frame_features.hpp"

#include "feature_support.hpp"
#include "spark3d/document/sketch_data.hpp"
#include "spark3d/generators/frames.hpp"

#include <array>
#include <limits>
#include <sstream>
#include <vector>

namespace spark3d::document {

namespace {

using namespace support;
using generators::FrameLine;
using kernel::Vec2;

/// A size as it is written on a drawing: 40 or 6.35.
std::string Size(double value) {
    std::ostringstream out;
    out << std::round(value * 100.0) / 100.0;
    return out.str();
}

struct Range {
    double least = std::numeric_limits<double>::max();
    double most = std::numeric_limits<double>::lowest();

    void Add(double value) {
        least = std::min(least, value);
        most = std::max(most, value);
    }
    [[nodiscard]] double Size() const { return most - least; }
    [[nodiscard]] double Middle() const { return 0.5 * (least + most); }
};

/// Points on the edges of a body, or of one of its faces.
std::vector<Vec3> PointsOf(const BodyView& body, const FaceRef* face) {
    std::vector<Vec3> points;
    const auto edges = KernelAdapter::EnumerateEdges(*body.shape);
    std::vector<int> wanted;
    if (face) {
        wanted = kernel::EdgesOfFace(*body.shape, face->currentIndex);
    } else {
        for (const auto& edge : edges) {
            wanted.push_back(edge.index);
        }
    }
    for (const int index : wanted) {
        const auto& edge = edges.at(static_cast<std::size_t>(index));
        points.push_back(edge.start);
        points.push_back(edge.end);
        if (edge.curveType != kernel::EdgeCurveType::Line) {
            if (const auto sampled = KernelAdapter::SampleEdge(*body.shape, index)) {
                points.insert(points.end(), sampled.value.begin(), sampled.value.end());
            }
        }
    }
    return points;
}

Range Along(const std::vector<Vec3>& points, const Vec3& direction) {
    Range range;
    for (const auto& p : points) {
        range.Add(Dot(p, direction));
    }
    return range;
}

/// The direction of the longest straight edge, or null when there is none.
std::optional<Vec3> LongestEdge(const Shape& shape) {
    double longest = 0.0;
    std::optional<Vec3> direction;
    for (const auto& edge : KernelAdapter::EnumerateEdges(shape)) {
        if (edge.curveType == kernel::EdgeCurveType::Line && edge.length > longest) {
            longest = edge.length;
            direction = UnitOr(edge.end - edge.start, {1, 0, 0});
        }
    }
    return direction;
}

std::string AddSketchLines(const std::string& id, const FeatureContext& context, std::vector<FrameLine>& lines) {
    const auto* f = FindActive(id, context, FeatureType::Sketch);
    if (!f || !f->sketch) {
        return SketchMissing(id);
    }
    for (const auto& curve : f->sketch->curves) {
        if (curve.construction) {
            continue;
        }
        const auto geometry = GeometryOf(*f->sketch, curve);
        const auto at = [&](std::size_t i) { return InSpace(f->plane, geometry.points.at(i)); };
        if (curve.kind == kernel::SketchCurveKind::Line) {
            lines.push_back({at(0), at(1), f->plane.normal});
        } else if (curve.kind == kernel::SketchCurveKind::Arc) {
            lines.push_back({at(1), at(2), f->plane.normal, true, at(0), f->plane.normal});
        } else {
            return "A frame follows lines and arcs only";
        }
    }
    return {};
}

std::string AddEdges(const FeatureNode& f, const FeatureContext& context, std::vector<FrameLine>& lines) {
    if (f.targetEdgeIds.empty()) {
        return {};
    }
    const BodyView body = context.findBody(f.toolBodyId);
    if (!body.shape || !body.edges) {
        return BodyMissing(f.toolBodyId);
    }
    for (const auto& id : f.targetEdgeIds) {
        const auto it = std::find_if(body.edges->begin(), body.edges->end(), [&](const EdgeRef& e) { return e.id == id; });
        if (it == body.edges->end()) {
            return "Edge not found: '" + id + "'";
        }
        const auto& edge = it->info;
        if (edge.curveType == kernel::EdgeCurveType::Line) {
            lines.push_back({edge.start, edge.end});
        } else if (edge.curveType == kernel::EdgeCurveType::Circle && !edge.closed) {
            lines.push_back({edge.start, edge.end, edge.axis, true, edge.center, edge.axis});
        } else {
            return "A frame follows straight edges and arcs only";
        }
    }
    return {};
}

Outcome Frame(const FeatureNode& f, const FeatureContext& context) {
    const int family = GetInt(f, param::kKind, static_cast<int>(generators::ProfileFamily::SquareTube));
    if (family < 0 || family >= generators::kProfileFamilies) {
        return Fail("Unknown kind of section");
    }
    generators::FrameSpec spec;
    spec.family = static_cast<generators::ProfileFamily>(family);
    const auto& sizes = generators::ProfileSizes(spec.family);
    const int size = GetInt(f, param::kSize, 0);
    const int corner = GetInt(f, param::kCorner, 0);
    if (size < 0 || size >= static_cast<int>(sizes.size())) {
        return Fail("This section has no such size");
    }
    if (corner < 0 || corner > static_cast<int>(generators::FrameCorner::None)) {
        return Fail("Unknown kind of corner");
    }
    spec.size = sizes[static_cast<std::size_t>(size)];
    spec.corner = static_cast<generators::FrameCorner>(corner);
    spec.turnDegrees = Get(f, param::kTurnDeg, 0.0);
    spec.alignU = std::clamp(GetInt(f, param::kAlignU, 0), -1, 1);
    spec.alignV = std::clamp(GetInt(f, param::kAlignV, 0), -1, 1);
    spec.gap = Get(f, param::kGap, 0.0);
    if (spec.gap < 0.0) {
        return Fail("The gap cannot be negative");
    }

    std::vector<FrameLine> lines;
    for (const auto& id : f.referenceFeatureIds) {
        if (auto error = AddSketchLines(id, context, lines); !error.empty()) {
            return Fail(std::move(error));
        }
    }
    if (auto error = AddEdges(f, context, lines); !error.empty()) {
        return Fail(std::move(error));
    }
    auto made = generators::MakeFrame(lines, spec);
    if (!made) {
        return Fail(made.error);
    }
    FeatureOutcome outcome;
    outcome.shape = made.value.front().shape;
    outcome.bodyName = spec.size.name;
    for (std::size_t i = 1; i < made.value.size(); ++i) {
        outcome.others.push_back(
            {f.outputBodyId + ".m" + std::to_string(i + 1), spec.size.name, made.value[i].shape, std::nullopt});
    }
    return Outcome::Success(std::move(outcome));
}

Outcome TrimToFace(const FeatureNode& f, const FeatureContext& context, const BodyView& member) {
    const auto target = FindTargetFace(context, f.toolBodyId, f.toolFaceId, true);
    if (!target.face) {
        return Fail(target.error);
    }
    if (f.toolBodyId == f.targetBodyId) {
        return Fail("Select a face of another body");
    }
    const auto direction = LongestEdge(*member.shape);
    if (!direction) {
        return Fail("Only a straight member can be trimmed to a face");
    }
    const Vec3 normal = target.face->info.normal;
    double slope = Dot(*direction, normal);
    if (std::abs(slope) < 1.0e-6) {
        return Fail("The member runs along this face and never meets it");
    }
    const Vec3 along = slope > 0.0 ? *direction : *direction * -1.0;
    slope = std::abs(slope);

    // The larger part of the member stays. `side` is 1 when that part lies where the normal points.
    const auto points = PointsOf(member, nullptr);
    const Range ends = Along(points, along);
    const Range heights = Along(points, normal);
    const double plane = Dot(target.face->info.centroid, normal);
    const double side = heights.Middle() >= plane ? 1.0 : -1.0;
    const double gap = Get(f, param::kGap, 0.0);
    const Vec3 at = target.face->info.centroid + normal * (side * gap);

    // The end that should touch the face grows until every side of the member is past the plane.
    const FaceRef* endFace = nullptr;
    for (const auto& face : *member.faces) {
        const double facing = Dot(face.info.normal, along) * -side;
        if (face.info.surfaceType == kernel::FaceSurfaceType::Plane && facing > 1.0e-3 &&
            (!endFace || face.info.area > endFace->info.area)) {
            endFace = &face;
        }
    }
    Shape shape = *member.shape;
    bool grown = false;
    if (endFace) {
        const Range from = Along(PointsOf(member, endFace), normal * side);
        const double missing = (from.most - Dot(at, normal) * side) / slope;
        if (missing > kTolerance) {
            const auto face = KernelAdapter::GetFaceSubShape(shape, endFace->currentIndex);
            const auto more = face ? kernel::ExtrudeFaces(face.value, along * (-side * (missing + 1.0))) : face;
            const auto longer = more ? kernel::UniteSolids({shape, more.value}) : more;
            if (!longer) {
                return Fail(longer.error);
            }
            shape = longer.value;
            grown = true;
        }
    }
    const double reach = 4.0 * (ends.Size() + heights.Size()) + 2.0 * std::abs(heights.Middle() - plane);
    const Vec3 out = normal * -side;
    const auto block = KernelAdapter::MakeBox(2.0 * reach, 2.0 * reach, reach, {-reach, -reach, 0.0});
    // The block lies around the member, wherever the face itself is.
    const Vec3 axisPoint = along * (Dot(at, normal) / slope);
    Vec3 middle{};
    for (const auto& p : points) {
        middle = middle + p * (1.0 / static_cast<double>(points.size()));
    }
    const Vec3 lateral = middle - along * (Dot(middle, normal) / slope);
    const auto placed =
        block ? kernel::PlaceOnFrame(block.value, {axisPoint + lateral, out, AnyPerpendicular(out)}) : block;
    kernel::TopologyHistory history;
    const auto cut = placed ? KernelAdapter::Boolean(shape, placed.value, kernel::BooleanOp::Cut, &history) : placed;
    if (!cut) {
        return Fail(cut.error);
    }
    if (std::abs(Volume(cut.value) - Volume(*member.shape)) < 1.0e-6 * Volume(*member.shape)) {
        return Fail("The member already ends at this face");
    }
    return grown ? Done(cut) : Done(cut, std::move(history));
}

Outcome TrimMember(const FeatureNode& f, const FeatureContext& context) {
    const BodyView member = context.findBody(f.targetBodyId);
    if (!member.shape || !member.faces) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    if (GetInt(f, param::kKind, 0) == static_cast<int>(TrimKind::ToFace)) {
        return TrimToFace(f, context, member);
    }
    const BodyView other = context.findBody(f.toolBodyId);
    if (!other.shape || f.toolBodyId == f.targetBodyId) {
        return Fail(f.toolBodyId == f.targetBodyId ? "Select another body to fit the member around" : BodyMissing(f.toolBodyId));
    }
    kernel::TopologyHistory history;
    const auto cut = KernelAdapter::Boolean(*member.shape, *other.shape, kernel::BooleanOp::Cut, &history);
    if (!cut) {
        return Fail(cut.error);
    }
    if (Volume(*member.shape) - Volume(cut.value) < 1.0e-6 * Volume(*member.shape)) {
        return Fail("The two bodies do not overlap");
    }
    if (SolidCount(cut.value) <= 1) {
        return Done(cut, std::move(history));
    }
    return Done(kernel::LargestSolid(cut.value)); // The stubs on the far side go.
}

Outcome EndCap(const FeatureNode& f, const FeatureContext& context) {
    if (f.targetFaceIds.empty()) {
        return Fail("Select the flat ends to close");
    }
    const double thickness = Get(f, param::kThickness, 5.0);
    const double margin = Get(f, param::kMargin, 0.0);
    if (thickness <= 0.0) {
        return Fail("The thickness must be more than 0");
    }
    const int kind = GetInt(f, param::kKind, 0);
    FeatureOutcome outcome;
    std::vector<Shape> taken;
    const BodyView body = context.findBody(f.targetBodyId);
    for (std::size_t i = 0; i < f.targetFaceIds.size(); ++i) {
        const auto target = FindTargetFace(context, f.targetBodyId, f.targetFaceIds[i], true);
        if (!target.face) {
            return Fail(target.error);
        }
        const Vec3 normal = target.face->info.normal;
        const auto face = KernelAdapter::GetFaceSubShape(*body.shape, target.face->currentIndex);
        if (!face) {
            return Fail(face.error);
        }
        const bool shorten = GetInt(f, param::kShorten, 0) != 0;
        if (shorten) {
            const auto slice = kernel::FillFace(face.value, 0.0);
            const auto solid = slice ? kernel::ExtrudeFaces(slice.value, normal * -thickness) : slice;
            if (!solid) {
                return Fail(solid.error);
            }
            taken.push_back(solid.value);
        }
        const Vec3 x = LongestEdge(face.value).value_or(AnyPerpendicular(normal));
        const Vec3 y = Cross(normal, x);
        const auto points = PointsOf(body, target.face);
        const Range across = Along(points, x);
        const Range up = Along(points, y);
        double width = across.Size() + 2.0 * margin;
        double height = up.Size() + 2.0 * margin;
        kernel::Result<Shape> plate;
        if (kind == static_cast<int>(CapShape::Rectangle)) {
            width = Get(f, param::kWidth, width);
            height = Get(f, param::kHeight, height);
            if (width <= 0.0 || height <= 0.0) {
                return Fail("The plate needs a width and a height");
            }
            const Vec3 middle = x * across.Middle() + y * up.Middle() + normal * Dot(points.front(), normal);
            plate = KernelAdapter::MakeRectangleFace(width, height, {middle, normal, x});
        } else {
            plate = kernel::FillFace(face.value, margin);
        }
        if (plate && shorten) {
            plate = kernel::TranslateShape(plate.value, normal * -thickness);
        }
        const auto cap = plate ? kernel::ExtrudeFaces(plate.value, normal * thickness) : plate;
        if (!cap) {
            return Fail(cap.error);
        }
        const std::string name = "Plate " + Size(width) + "x" + Size(height) + "x" + Size(thickness);
        if (i == 0) {
            outcome.shape = cap.value;
            outcome.bodyName = name;
        } else {
            outcome.others.push_back(
                {f.outputBodyId + ".cap" + std::to_string(i + 1), name, cap.value, std::nullopt});
        }
    }
    if (!taken.empty()) {
        kernel::TopologyHistory history;
        const auto tool = kernel::UniteSolids(taken);
        const auto shorter =
            tool ? KernelAdapter::Boolean(*body.shape, tool.value, kernel::BooleanOp::Cut, &history) : tool;
        if (!shorter) {
            return Fail(shorter.error);
        }
        if (SolidCount(shorter.value) != 1) {
            return Fail("The member is too short for these caps");
        }
        outcome.changedTarget = shorter.value;
        outcome.history = std::move(history);
    }
    return Outcome::Success(std::move(outcome));
}

Outcome Gusset(const FeatureNode& f, const FeatureContext& context) {
    const auto first = FindTargetFace(context, f.targetBodyId, f.targetFaceId, true);
    if (!first.face) {
        return Fail(first.error);
    }
    const auto second = FindTargetFace(context, f.toolBodyId, f.toolFaceId, true);
    if (!second.face) {
        return Fail(second.error);
    }
    const double leg = Get(f, param::kLeg, 50.0);
    const double leg2 = Get(f, param::kLeg2, leg);
    const double thickness = Get(f, param::kThickness, 5.0);
    const double notch = Get(f, param::kNotch, 0.0);
    const double tip = Get(f, param::kChamfer, 0.0); // Height of the blunt ends
    const int count = GetInt(f, param::kCount, 1);
    if (leg <= 0.0 || leg2 <= 0.0 || thickness <= 0.0) {
        return Fail("The gusset needs two legs and a thickness");
    }
    if (notch < 0.0 || tip < 0.0 || notch + tip >= std::min(leg, leg2)) {
        return Fail("The cut corners are too large for the legs");
    }
    if (count < 1 || count > 50) {
        return Fail("Choose 1 to 50 gussets");
    }
    const Vec3 n1 = first.face->info.normal;
    const Vec3 n2 = second.face->info.normal;
    const Vec3 crossing = Cross(n1, n2);
    if (Length(crossing) < 1.0e-3) {
        return Fail("The two faces must stand at an angle to each other");
    }
    const Vec3 line = UnitOr(crossing, {0, 0, 1});
    // A point on both planes, as a sum of the two normals
    const double d1 = Dot(first.face->info.centroid, n1);
    const double d2 = Dot(second.face->info.centroid, n2);
    const double c = Dot(n1, n2);
    const double k = 1.0 - c * c;
    const Vec3 corner = n1 * ((d1 - c * d2) / k) + n2 * ((d2 - c * d1) / k);
    const Vec3 along1 = UnitOr(n2 - n1 * c, {1, 0, 0}); // In the first face, away from the second
    const Vec3 along2 = UnitOr(n1 - n2 * c, {0, 1, 0});

    const Range one = Along(PointsOf(first.body, first.face), line);
    const Range two = Along(PointsOf(second.body, second.face), line);
    const double from = std::max(one.least, two.least);
    const double to = std::min(one.most, two.most);
    if (to - from < kTolerance) {
        return Fail("The two faces do not lie side by side");
    }
    std::vector<Vec3> outline;
    if (notch > 0.0) {
        outline = {along2 * notch, along1 * notch};
    } else {
        outline = {Vec3{}};
    }
    outline.push_back(along1 * leg);
    if (tip > 0.0) {
        outline.push_back(along1 * leg + along2 * tip);
        outline.push_back(along2 * leg2 + along1 * tip);
    }
    outline.push_back(along2 * leg2);

    FeatureOutcome outcome;
    outcome.bodyName = "Gusset " + Size(leg) + "x" + Size(leg2) + "x" + Size(thickness);
    for (int i = 0; i < count; ++i) {
        const double share = count == 1 ? 0.5 : static_cast<double>(i) / (count - 1);
        const double at = count == 1 ? from + share * (to - from) - 0.5 * thickness
                                     : from + share * (to - from - thickness);
        const Vec3 base = corner + line * (at + Get(f, param::kOffset, 0.0) - Dot(corner, line));
        std::vector<Vec2> corners;
        for (const auto& p : outline) {
            corners.push_back({Dot(p, along1), Dot(p, Cross(line, along1))});
        }
        const auto face = KernelAdapter::MakePolygonFace(corners, {base, line, along1});
        const auto plate = face ? kernel::ExtrudeFaces(face.value, line * thickness) : face;
        if (!plate) {
            return Fail(plate.error);
        }
        if (i == 0) {
            outcome.shape = plate.value;
        } else {
            outcome.others.push_back({f.outputBodyId + ".g" + std::to_string(i + 1), outcome.bodyName, plate.value,
                                      std::nullopt});
        }
    }
    return Outcome::Success(std::move(outcome));
}

} // namespace

Outcome EvaluateFrame(const FeatureNode& f, const FeatureContext& context) {
    switch (f.type) {
    case FeatureType::Frame: return Frame(f, context);
    case FeatureType::TrimMember: return TrimMember(f, context);
    case FeatureType::EndCap: return EndCap(f, context);
    case FeatureType::Gusset: return Gusset(f, context);
    default: return Fail("Not a part of a frame");
    }
}

} // namespace spark3d::document
