#include "spark3d/mbd/part_features.hpp"

#include "math.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/document/noted_threads.hpp"
#include "spark3d/drawing/feature_notes.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepClass_FaceClassifier.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepGProp.hxx>
#include <BRepTools.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <NCollection_IndexedMap.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <gp_Cone.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Pln.hxx>
#include <gp_Sphere.hxx>
#include <gp_Torus.hxx>

#include <algorithm>

namespace spark3d::mbd {

using namespace math;

namespace {

Vec3 From(const gp_Pnt& p) { return {p.X(), p.Y(), p.Z()}; }
Vec3 From(const gp_Dir& d) { return {d.X(), d.Y(), d.Z()}; }

/// The same axis has the same direction on every face, so that signs do not depend on how it was made.
Vec3 Canonical(const Vec3& d) {
    const double first = std::abs(d.x) > 1.0e-9 ? d.x : std::abs(d.y) > 1.0e-9 ? d.y
                                                                               : d.z;
    return first < 0.0 ? Mul(d, -1.0) : d;
}

void AddOutline(const TopoDS_Edge& edge, std::vector<Vec3>& out) {
    if (BRep_Tool::Degenerated(edge)) {
        return;
    }
    const BRepAdaptor_Curve curve(edge);
    const int steps = curve.GetType() == GeomAbs_Line ? 1 : 24;
    for (int i = 0; i <= steps; ++i) {
        out.push_back(From(curve.Value(curve.FirstParameter() + (curve.LastParameter() - curve.FirstParameter()) * i / steps)));
    }
}

Feature LookAt(const TopoDS_Face& face) {
    Feature out;
    const BRepAdaptor_Surface surface(face);
    const bool reversed = face.Orientation() == TopAbs_REVERSED;
    using Shape = Feature::Shape;
    // A surface of revolution points outwards when its axes are right-handed.
    const auto round = [&](Shape shape, const gp_Ax3& axes, double radius) {
        out.shape = shape;
        out.point = From(axes.Location());
        out.direction = Canonical(From(axes.Direction()));
        out.radius = radius;
        out.sweep = std::min(2.0 * kPi, surface.LastUParameter() - surface.FirstUParameter());
        out.inside = reversed == axes.Direct();
    };
    switch (surface.GetType()) {
    case GeomAbs_Plane: {
        const gp_Ax3 axes = surface.Plane().Position();
        out.shape = Shape::Plane;
        out.point = From(axes.Location());
        const gp_Dir normal = gp_Dir(axes.XDirection().Crossed(axes.YDirection()));
        out.direction = Mul(From(normal), reversed ? -1.0 : 1.0);
        break;
    }
    case GeomAbs_Cylinder:
        round(Shape::Cylinder, surface.Cylinder().Position(), surface.Cylinder().Radius());
        break;
    case GeomAbs_Cone:
        round(Shape::Cone, surface.Cone().Position(), surface.Cone().RefRadius());
        out.halfAngle = std::abs(surface.Cone().SemiAngle());
        out.tip = From(surface.Cone().Apex());
        break;
    case GeomAbs_Sphere:
        round(Shape::Sphere, surface.Sphere().Position(), surface.Sphere().Radius());
        break;
    case GeomAbs_Torus:
        round(Shape::Torus, surface.Torus().Position(), surface.Torus().MajorRadius());
        break;
    default:
        break;
    }
    for (TopExp_Explorer edges(face, TopAbs_EDGE); edges.More(); edges.Next()) {
        AddOutline(TopoDS::Edge(edges.Current()), out.outline);
    }
    GProp_GProps properties;
    BRepGProp::SurfaceProperties(face, properties);
    out.area = properties.Mass();
    // The middle of the parameters is on the surface, but may lie in a hole of the face.
    double u1 = 0.0;
    double u2 = 0.0;
    double v1 = 0.0;
    double v2 = 0.0;
    BRepTools::UVBounds(face, u1, u2, v1, v2);
    for (const double share : {0.5, 0.3, 0.7, 0.15, 0.85, 0.05, 0.95}) {
        bool found = false;
        for (const double other : {0.5, 0.2, 0.8, 0.05, 0.95}) {
            const gp_Pnt2d at(u1 + share * (u2 - u1), v1 + other * (v2 - v1));
            const BRepClass_FaceClassifier where(face, at, 1.0e-7);
            if (where.State() == TopAbs_IN) {
                out.middle = From(surface.Value(at.X(), at.Y()));
                found = true;
                break;
            }
        }
        if (found) {
            return out;
        }
    }
    out.middle = out.outline.empty() ? out.point : out.outline.front();
    return out;
}

Feature LookAt(const TopoDS_Edge& edge) {
    Feature out;
    if (BRep_Tool::Degenerated(edge)) {
        return out;
    }
    const BRepAdaptor_Curve curve(edge);
    AddOutline(edge, out.outline);
    out.middle = From(curve.Value(0.5 * (curve.FirstParameter() + curve.LastParameter())));
    if (curve.GetType() == GeomAbs_Line) {
        out.shape = Feature::Shape::StraightEdge;
        out.point = From(curve.Line().Location());
        out.direction = Canonical(From(curve.Line().Direction()));
    } else if (curve.GetType() == GeomAbs_Circle) {
        out.shape = Feature::Shape::RoundEdge;
        out.point = From(curve.Circle().Location());
        out.direction = Canonical(From(curve.Circle().Axis().Direction()));
        out.radius = curve.Circle().Radius();
        out.sweep = curve.LastParameter() - curve.FirstParameter();
    }
    return out;
}

} // namespace

struct PartFeatures::Body {
    kernel::Shape shape;
    using Items = NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher>;
    Items faces;
    Items edges;
    std::map<std::string, int> faceIndex;
    std::map<std::string, int> edgeIndex;
    std::vector<drawing::ModelThread> threads;
    std::vector<std::pair<drawing::Frame, std::vector<drawing::Hole>>> holes; // By where they are seen from
    std::vector<int> pieceOf; // For each face, the number of its solid

    [[nodiscard]] TopoDS_Shape Item(const Reference& reference) const {
        const auto& index = reference.edge ? edgeIndex : faceIndex;
        const auto& items = reference.edge ? edges : faces;
        const auto it = index.find(reference.item);
        return it == index.end() || it->second < 0 || it->second >= items.Extent() ? TopoDS_Shape() : items(it->second + 1);
    }
};

PartFeatures::PartFeatures(const document::ICommandSession& session)
    : unit_(document::MillimetersIn(document::UnitOf(session))) {
    auto& all = box_;
    bool first = true;
    const auto threads = document::NotedThreads(session);
    for (const auto& summary : session.ListBodies()) {
        auto shape = session.GetBodyShape(summary.id);
        if (!shape) {
            continue;
        }
        auto body = std::make_unique<Body>();
        body->shape = shape.value;
        if (const auto noted = threads.find(summary.id); noted != threads.end()) {
            for (const auto& t : noted->second) {
                if (!t.onlyShown) {
                    body->threads.push_back({t.face, t.pitch, t.length, t.unified, t.leftHanded, t.tolerance, t.fromFarEnd, t.depth, t.isCut});
                }
            }
        }
        TopExp::MapShapes(kernel::OcctShape(shape.value), TopAbs_FACE, body->faces);
        TopExp::MapShapes(kernel::OcctShape(shape.value), TopAbs_EDGE, body->edges);
        body->pieceOf.assign(static_cast<std::size_t>(body->faces.Extent()), 0);
        int piece = 0;
        for (TopExp_Explorer solids(kernel::OcctShape(shape.value), TopAbs_SOLID); solids.More(); solids.Next(), ++piece) {
            for (TopExp_Explorer faces(solids.Current(), TopAbs_FACE); faces.More(); faces.Next()) {
                body->pieceOf.at(static_cast<std::size_t>(body->faces.FindIndex(faces.Current()) - 1)) = piece;
            }
        }
        const bool isMesh = kernel::IsMesh(shape.value); // Its faces have no surface to measure.
        for (const auto& face : isMesh ? std::vector<document::FaceRef>{} : session.ListFaces(summary.id)) {
            body->faceIndex.emplace(face.id, face.currentIndex);
            faces_.push_back({summary.id, face.id, false});
        }
        for (const auto& edge : isMesh ? std::vector<document::EdgeRef>{} : session.ListEdges(summary.id)) {
            body->edgeIndex.emplace(edge.id, edge.currentIndex);
        }
        if (const auto box = session.GetBodyBoundingBox(summary.id)) {
            const auto& [low, high] = box.value;
            all = first ? box.value
                        : kernel::BoundingBox{{std::min(all.min.x, low.x), std::min(all.min.y, low.y), std::min(all.min.z, low.z)},
                                              {std::max(all.max.x, high.x), std::max(all.max.y, high.y), std::max(all.max.z, high.z)}};
            first = false;
        }
        bodies_.emplace(summary.id, std::move(body));
    }
}

PartFeatures::~PartFeatures() = default;

const Feature* PartFeatures::Find(const Reference& reference) const {
    if (const auto it = known_.find(reference); it != known_.end()) {
        return it->second.get();
    }
    std::unique_ptr<Feature> feature;
    if (const auto body = bodies_.find(reference.body); body != bodies_.end()) {
        const TopoDS_Shape item = body->second->Item(reference);
        if (!item.IsNull()) {
            feature = std::make_unique<Feature>(reference.edge ? LookAt(TopoDS::Edge(item)) : LookAt(TopoDS::Face(item)));
        }
    }
    return known_.emplace(reference, std::move(feature)).first->second.get();
}

kernel::Shape PartFeatures::ShapeOf(const Reference& reference) const {
    const auto body = bodies_.find(reference.body);
    return body == bodies_.end() ? kernel::Shape{} : kernel::FromOcctShape(body->second->Item(reference));
}

const drawing::Hole* PartFeatures::HoleAt(const Reference& wall) const {
    if (const auto it = holes_.find(wall); it != holes_.end()) {
        return it->second ? &*it->second : nullptr;
    }
    auto& best = holes_[wall];
    const auto* face = wall.edge ? nullptr : Find(wall);
    if (!face || face->shape != Feature::Shape::Cylinder || !face->inside) {
        return nullptr;
    }
    auto& body = *bodies_.at(wall.body);
    const Vec3 right = math::Unit(Cross(std::abs(face->direction.x) < 0.9 ? Vec3{1.0, 0.0, 0.0} : Vec3{0.0, 1.0, 0.0}, face->direction));
    for (const double side : {1.0, -1.0}) {
        const Vec3 toward = Mul(face->direction, side);
        const drawing::Frame frame{right, Cross(toward, right)};
        auto seen = std::find_if(body.holes.begin(), body.holes.end(), [&](const auto& each) {
            return Dot(drawing::TowardViewer(each.first), toward) > 1.0 - 1.0e-9;
        });
        if (seen == body.holes.end()) {
            body.holes.emplace_back(frame, drawing::HolesOf(body.shape, body.threads, frame));
            seen = std::prev(body.holes.end());
        }
        constexpr double kNear = 2.0e-3; // Their places are rounded.
        const Vec3 across = seen->first.right;
        const Vec3 up = seen->first.up;
        for (const auto& hole : seen->second) {
            const bool isIt = std::hypot(Dot(face->point, across) - hole.at.u, Dot(face->point, up) - hole.at.v) < kNear && std::abs(hole.diameter - 2.0 * face->radius) < kNear;
            const auto mouth = [](const drawing::Hole& of) { return std::max(of.boreDiameter, of.sinkDiameter); };
            if (isIt && (!best || mouth(hole) > mouth(*best))) { // From the side of its counterbore
                best = hole;
            }
        }
    }
    return best ? &*best : nullptr;
}

bool PartFeatures::AreOnOnePiece(const Reference& face, const Reference& other) const {
    const auto body = face.body == other.body ? bodies_.find(face.body) : bodies_.end();
    if (body == bodies_.end()) {
        return false;
    }
    const auto piece = [&](const Reference& of) {
        const auto it = body->second->faceIndex.find(of.item);
        const bool isKnown = it != body->second->faceIndex.end() && it->second >= 0 && it->second < static_cast<int>(body->second->pieceOf.size());
        return isKnown ? body->second->pieceOf[static_cast<std::size_t>(it->second)] : -1;
    };
    return piece(face) >= 0 && piece(face) == piece(other);
}

Vec3 PartFeatures::Nearest(const Reference& reference, const Vec3& at) const {
    const auto body = bodies_.find(reference.body);
    const TopoDS_Shape item = body == bodies_.end() ? TopoDS_Shape() : body->second->Item(reference);
    if (item.IsNull()) {
        return at;
    }
    const BRepExtrema_DistShapeShape distance(BRepBuilderAPI_MakeVertex(gp_Pnt(at.x, at.y, at.z)).Vertex(), item);
    return distance.IsDone() && distance.NbSolution() > 0 ? From(distance.PointOnShape2(1)) : at;
}

bool SameRoundFeature(const Feature& a, const Feature& b) {
    const bool cylinders = a.shape == Feature::Shape::Cylinder && b.shape == Feature::Shape::Cylinder;
    return cylinders && a.inside == b.inside && std::abs(a.radius - b.radius) < 1.0e-5 && Parallel(a.direction, b.direction) &&
           FromAxis(b.point, a.point, a.direction) < 1.0e-5;
}

} // namespace spark3d::mbd
