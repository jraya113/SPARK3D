#include "spark3d/mbd/welds.hpp"

#include "math.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Section.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepGProp.hxx>
#include <BRepLProp_SLProps.hxx>
#include <BRepOffsetAPI_ThruSections.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <BRep_Tool.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <GProp_GProps.hxx>
#include <GeomAPI_ProjectPointOnSurf.hxx>
#include <Standard_Failure.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <gp_Circ.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <locale>
#include <numeric>
#include <sstream>

namespace spark3d::mbd {

using namespace math;
using drawing::ModelWeld;
using drawing::Weld;
using drawing::WeldKind;
using drawing::WeldSign;

namespace {

constexpr double kTouch = 1.0e-4; // Faces that are nearer than this meet, in mm

gp_Pnt Point(const Vec3& v) { return {v.x, v.y, v.z}; }
Vec3 From(const gp_Pnt& p) { return {p.X(), p.Y(), p.Z()}; }
Vec3 From(const gp_Dir& d) { return {d.X(), d.Y(), d.Z()}; }

/// Reads a text from left to right. A comma counts as a decimal point.
class Reader {
public:
    explicit Reader(std::string text)
        : text_(std::move(text)) {
        std::replace(text_.begin(), text_.end(), ',', '.');
        for (std::size_t at = 0; (at = text_.find("\u00d7")) != std::string::npos;) {
            text_.replace(at, 2, "x");
        }
        std::erase(text_, ' ');
    }
    bool Take(char c) {
        const bool found = at_ < text_.size() && text_[at_] == c;
        at_ += found ? 1 : 0;
        return found;
    }
    /// Larger than zero.
    std::optional<double> Number() {
        const auto end = std::min(text_.find_first_not_of("0123456789.", at_), text_.size());
        std::istringstream in(text_.substr(at_, end - at_));
        in.imbue(std::locale::classic());
        double value = 0.0;
        if (!(in >> value) || !in.eof() || value <= 0.0 || value > 1.0e6) {
            return std::nullopt;
        }
        at_ = end;
        return value;
    }
    [[nodiscard]] bool AtEnd() const { return at_ == text_.size(); }

private:
    std::string text_;
    std::size_t at_ = 0;
};

/// The first number of a text such as "8 (10)" or "60°".
std::optional<double> FirstNumber(const std::string& text) {
    return Reader(text).Number();
}

double DistanceTo(const TopoDS_Shape& shape, const Vec3& at) {
    const BRepExtrema_DistShapeShape distance(BRepBuilderAPI_MakeVertex(Point(at)).Vertex(), shape);
    return distance.IsDone() ? distance.Value() : 1.0e9;
}

/// Points out of the material.
std::optional<Vec3> NormalAt(const TopoDS_Face& face, const Vec3& at) {
    const GeomAPI_ProjectPointOnSurf nearest(Point(at), BRep_Tool::Surface(face));
    if (nearest.NbPoints() == 0) {
        return std::nullopt;
    }
    double u = 0.0;
    double v = 0.0;
    nearest.LowerDistanceParameters(u, v);
    const BRepAdaptor_Surface surface(face, false);
    BRepLProp_SLProps properties(surface, u, v, 1, 1.0e-7);
    if (!properties.IsNormalDefined()) {
        return std::nullopt;
    }
    const Vec3 normal = From(properties.Normal());
    return face.Orientation() == TopAbs_REVERSED ? Mul(normal, -1.0) : normal;
}

/// Where a wall and a base meet, as seen across the joint.
struct Corner {
    Vec3 root{};
    Vec3 first{};  // Along the first face, away from the other one
    Vec3 second{};
    [[nodiscard]] double Angle() const { return std::acos(std::clamp(Dot(first, second), -1.0, 1.0)); }
};

struct Joint {
    TopoDS_Face first;
    TopoDS_Face second;
    std::vector<TopoDS_Edge> edges;

    [[nodiscard]] double Length() const {
        return std::accumulate(edges.begin(), edges.end(), 0.0, [](double sum, const TopoDS_Edge& edge) {
            return sum + GCPnts_AbscissaPoint::Length(BRepAdaptor_Curve(edge));
        });
    }
};

/// Nothing when the faces do not form an inside corner there.
std::optional<Corner> CornerAt(const Joint& joint, const BRepAdaptor_Curve& curve, double parameter) {
    gp_Pnt at;
    gp_Vec along;
    curve.D1(parameter, at, along);
    Corner out;
    out.root = From(at);
    const auto one = NormalAt(joint.first, out.root);
    const auto two = NormalAt(joint.second, out.root);
    if (!one || !two || along.Magnitude() < 1.0e-9 || Length(Cross(*one, *two)) < 0.05) {
        return std::nullopt;
    }
    const Vec3 way = Unit({along.X(), along.Y(), along.Z()});
    out.first = Unit(Cross(*one, way));
    out.second = Unit(Cross(*two, way));
    if (Dot(out.first, *two) < 0.0) {
        out.first = Mul(out.first, -1.0);
    }
    if (Dot(out.second, *one) < 0.0) {
        out.second = Mul(out.second, -1.0);
    }
    return out;
}

Joint JointOf(const TopoDS_Face& first, const TopoDS_Face& second) {
    Joint joint{first, second, {}};
    BRepAlgoAPI_Section section(first, second, false);
    section.Build();
    if (!section.IsDone()) {
        return joint;
    }
    for (TopExp_Explorer it(section.Shape(), TopAbs_EDGE); it.More(); it.Next()) {
        const auto& edge = TopoDS::Edge(it.Current());
        if (BRep_Tool::Degenerated(edge)) {
            continue;
        }
        const BRepAdaptor_Curve curve(edge);
        const auto corner = CornerAt(joint, curve, 0.5 * (curve.FirstParameter() + curve.LastParameter()));
        constexpr double kStep = 0.05;
        // On the outside of a corner, the way along one face leaves the other one.
        if (corner && DistanceTo(first, Add(corner->root, Mul(corner->first, kStep))) < 0.2 * kStep &&
            DistanceTo(second, Add(corner->root, Mul(corner->second, kStep))) < 0.2 * kStep) {
            joint.edges.push_back(edge);
        }
    }
    return joint;
}

/// The edges at which two faces lie against each other or across a gap, as in a butt joint.
Joint ButtJointOf(const TopoDS_Face& first, const TopoDS_Face& second, double gap) {
    Joint joint{first, second, {}};
    for (const auto& [own, other] : {std::pair{first, second}, std::pair{second, first}}) {
        for (TopExp_Explorer it(own, TopAbs_EDGE); it.More(); it.Next()) {
            const auto& edge = TopoDS::Edge(it.Current());
            if (BRep_Tool::Degenerated(edge)) {
                continue;
            }
            const BRepAdaptor_Curve curve(edge);
            const double from = curve.FirstParameter();
            const double to = curve.LastParameter();
            const auto isNear = [&](double share) { return DistanceTo(other, From(curve.Value(from + share * (to - from)))) < gap + kTouch; };
            if (isNear(0.0) && isNear(0.5) && isNear(1.0)) {
                joint.edges.push_back(edge);
            }
        }
        if (!joint.edges.empty()) {
            break; // The edges of the other face are the same ones.
        }
    }
    return joint;
}

TopoDS_Wire Triangle(const Corner& corner, const Legs& legs) {
    BRepBuilderAPI_MakePolygon polygon;
    polygon.Add(Point(corner.root));
    polygon.Add(Point(Add(corner.root, Mul(corner.first, legs.first))));
    polygon.Add(Point(Add(corner.root, Mul(corner.second, legs.second))));
    polygon.Close();
    return polygon.Wire();
}

/// One piece of a fillet along an edge. Null when it cannot be made.
TopoDS_Shape Bead(const Joint& joint, const BRepAdaptor_Curve& curve, double from, double to, const std::string& size) {
    const auto start = CornerAt(joint, curve, from);
    if (!start) {
        return {};
    }
    const auto legs = LegsOf(size, start->Angle());
    if (!legs) {
        return {};
    }
    const auto middle = CornerAt(joint, curve, 0.5 * (from + to));
    const bool isEven = middle && std::abs(middle->Angle() - start->Angle()) < 1.0e-4;
    if (curve.GetType() == GeomAbs_Line && isEven && Dot(middle->first, start->first) > 0.99999) {
        return BRepPrimAPI_MakePrism(BRepBuilderAPI_MakeFace(Triangle(*start, *legs)).Face(), gp_Vec(curve.Value(from), curve.Value(to))).Shape();
    }
    if (curve.GetType() == GeomAbs_Circle && isEven) {
        const auto axis = curve.Circle().Axis();
        const Vec3 turned = From(gp_Pnt(gp_Pnt(Point(start->first)).Rotated(gp_Ax1(gp_Pnt(0.0, 0.0, 0.0), axis.Direction()), 0.5 * (to - from))));
        if (Dot(turned, middle->first) > 0.99999) {
            return BRepPrimAPI_MakeRevol(BRepBuilderAPI_MakeFace(Triangle(*start, *legs)).Face(), axis, to - from).Shape();
        }
    }
    BRepOffsetAPI_ThruSections loft(true, true);
    constexpr int kSteps = 24;
    for (int i = 0; i <= kSteps; ++i) {
        const auto corner = CornerAt(joint, curve, from + (to - from) * i / kSteps);
        const auto own = corner ? LegsOf(size, corner->Angle()) : std::nullopt;
        if (!own) {
            return {};
        }
        loft.AddWire(Triangle(*corner, *own));
    }
    loft.Build();
    return loft.IsDone() ? loft.Shape() : TopoDS_Shape();
}

/// Where the pieces are along a joint of this length. `shift` moves them by half a pitch.
std::vector<std::pair<double, double>> Spans(const WeldPieces& pieces, double length, bool shift) {
    if (pieces.each <= 0.0) {
        return {{0.0, length}};
    }
    if (pieces.pitch <= 0.0) {
        const double each = std::min(pieces.each, length);
        return {{0.5 * (length - each), 0.5 * (length + each)}};
    }
    int count = std::max(1, static_cast<int>(std::floor((length - pieces.each) / pieces.pitch + 1.0e-6)) + 1);
    if (pieces.count > 0) {
        count = std::min(count, pieces.count);
    }
    const double used = pieces.each + pieces.pitch * (count - 1);
    const double begin = 0.5 * (length - used) + (shift ? 0.5 * pieces.pitch : 0.0);
    std::vector<std::pair<double, double>> spans;
    for (int i = 0; i < count && i < 10000; ++i) {
        const double from = std::max(0.0, begin + pieces.pitch * i);
        const double to = std::min(length, begin + pieces.pitch * i + pieces.each);
        if (to - from > 0.01) {
            spans.emplace_back(from, to);
        }
    }
    return spans;
}

bool Lies(const Feature& a, const Feature& b) {
    if (a.shape == Feature::Shape::Plane && b.shape == Feature::Shape::Plane) {
        return Dot(a.direction, b.direction) < -0.999;
    }
    return a.shape == Feature::Shape::Cylinder && b.shape == Feature::Shape::Cylinder && a.inside != b.inside && Parallel(a.direction, b.direction) &&
           FromAxis(b.point, a.point, a.direction) < kTouch;
}

/// The joints of a wall all the way around it.
struct Loop {
    std::vector<Joint> arrow;
    std::vector<Joint> other; // On the inside of a tube, or the outside if that is where the arrow points
    bool isClosed = false;

    [[nodiscard]] double Length() const {
        return std::accumulate(arrow.begin(), arrow.end(), 0.0, [](double sum, const Joint& joint) { return sum + joint.Length(); });
    }
};

/// Follows the seam from `start` through the joints of the other faces.
Loop LoopOf(const Joint& start, std::vector<Joint> rest) {
    Loop out{{start}, {}, false};
    std::vector<gp_Pnt> ends;
    const auto endsOf = [](const Joint& joint) {
        std::vector<gp_Pnt> points;
        for (const auto& edge : joint.edges) {
            const BRepAdaptor_Curve curve(edge);
            points.push_back(curve.Value(curve.FirstParameter()));
            points.push_back(curve.Value(curve.LastParameter()));
        }
        return points;
    };
    const auto meeting = [&](const gp_Pnt& at) {
        return std::count_if(ends.begin(), ends.end(), [&](const gp_Pnt& end) { return end.Distance(at) < kTouch; });
    };
    ends = endsOf(start);
    for (bool found = true; found;) {
        found = false;
        for (auto it = rest.begin(); it != rest.end() && !found; ++it) {
            const auto own = endsOf(*it);
            if (std::any_of(own.begin(), own.end(), [&](const gp_Pnt& at) { return meeting(at) > 0; })) {
                ends.insert(ends.end(), own.begin(), own.end());
                out.arrow.push_back(std::move(*it));
                rest.erase(it);
                found = true;
            }
        }
    }
    out.isClosed = std::all_of(ends.begin(), ends.end(), [&](const gp_Pnt& at) { return meeting(at) > 1; });
    // A wall from edge to edge of its plate has a seam on each side.
    auto& to = out.isClosed ? out.other : out.arrow;
    to.insert(to.end(), std::make_move_iterator(rest.begin()), std::make_move_iterator(rest.end()));
    return out;
}

/// Adds the weld on one side. A text in `problem` says what is wrong.
void AddSide(const WeldSign& sign, const std::vector<Joint>& joints, bool shift, ModelWeld& out) {
    const auto pieces = PiecesOf(sign.length);
    if (!pieces) {
        out.problem = "The length \"" + sign.length + "\" is not like 30, 30-60 or 3x30 (60)";
        return;
    }
    const bool isFillet = sign.kind == WeldKind::Fillet;
    const auto area = GrooveArea(sign);
    if (isFillet && !LegsOf(sign.size, 0.5 * kPi)) {
        out.problem = "The size of a fillet must be like 6, 6x8 or a4";
        return;
    }
    if (!isFillet && !area) {
        out.problem = sign.size.empty() ? "Without a depth, there is no weight" : "The symbol does not say enough for the weight";
    }
    for (const auto& joint : joints) {
        for (const auto& edge : joint.edges) {
            const BRepAdaptor_Curve curve(edge);
            const double length = GCPnts_AbscissaPoint::Length(curve);
            for (const auto& [from, to] : Spans(*pieces, length, shift)) {
                out.length += to - from;
                if (!isFillet) {
                    out.volume += area.value_or(0.0) * (to - from);
                    continue;
                }
                const auto at = [&](double along) {
                    return along <= 0.0      ? curve.FirstParameter()
                           : along >= length ? curve.LastParameter()
                                             : GCPnts_AbscissaPoint(curve, along, curve.FirstParameter()).Parameter();
                };
                const TopoDS_Shape bead = Bead(joint, curve, at(from), at(to), sign.size);
                if (bead.IsNull()) {
                    out.problem = "A part of the weld could not be made";
                    continue;
                }
                GProp_GProps properties;
                BRepGProp::VolumeProperties(bead, properties);
                out.volume += std::abs(properties.Mass());
                out.beads.push_back(kernel::FromOcctShape(bead));
            }
        }
    }
}

TopoDS_Face FaceOf(const Reference& reference, const PartFeatures& part) {
    const auto shape = part.ShapeOf(reference);
    const TopoDS_Shape& face = kernel::OcctShape(shape);
    return face.IsNull() || face.ShapeType() != TopAbs_FACE ? TopoDS_Face() : TopoDS::Face(face);
}

ModelWeld Work(const Weld& weld, const std::vector<Reference>& on, const PartFeatures& part) {
    ModelWeld out;
    const std::array faces{FaceOf(on[0], part), FaceOf(on[1], part)};
    const std::array features{part.Find(on[0]), part.Find(on[1])};
    if (faces[0].IsNull() || faces[1].IsNull() || !features[0] || !features[1]) {
        out.problem = "Pick two faces that meet";
        return out;
    }
    const auto needsCorner = [](const std::optional<WeldSign>& sign) { return sign && sign->kind == WeldKind::Fillet; };
    double gap = 0.0;
    for (const auto* side : {&weld.arrow, &weld.other}) {
        gap = std::max(gap, *side ? FirstNumber((*side)->root).value_or(0.0) : 0.0);
    }
    const Joint corner = JointOf(faces[0], faces[1]);
    const Joint joint = corner.edges.empty() ? ButtJointOf(faces[0], faces[1], gap) : corner;
    if (joint.edges.empty()) {
        out.problem = gap > 0.0 ? "These faces do not meet within the root gap" : "These faces do not meet";
        return out;
    }
    if (corner.edges.empty() && (needsCorner(weld.arrow) || needsCorner(weld.other))) {
        out.problem = "A fillet needs two faces that form an inside corner";
        return out;
    }
    {
        const BRepAdaptor_Curve curve(joint.edges.front());
        out.middle = From(curve.Value(0.5 * (curve.FirstParameter() + curve.LastParameter())));
    }

    std::vector<Joint> arrow{joint};
    std::vector<Joint> other;
    // The larger face is the plate that the wall stands on.
    const std::size_t base = features[0]->area > features[1]->area ? 0 : 1;
    const auto withWall = [&](const TopoDS_Face& wall, std::size_t plate) { return plate == 0 ? JointOf(faces[0], wall) : JointOf(wall, faces[1]); };
    if (corner.edges.empty()) {
        other = arrow; // The other side of a butt joint is as long.
    } else if (weld.allAround) {
        const auto around = [&](std::size_t wall) {
            std::vector<Joint> more;
            for (const auto& face : part.Faces()) {
                if (face != on[wall] && face != on[1 - wall] && part.AreOnOnePiece(face, on[wall])) {
                    if (Joint next = withWall(FaceOf(face, part), 1 - wall); !next.edges.empty()) {
                        more.push_back(std::move(next));
                    }
                }
            }
            return LoopOf(joint, std::move(more));
        };
        Loop loop = around(1 - base);
        if (!loop.isClosed) {
            // The side of a long post is larger than the plate under it.
            if (Loop swapped = around(base); swapped.isClosed || swapped.Length() > loop.Length() + kTouch) {
                loop = std::move(swapped);
            }
        }
        arrow = std::move(loop.arrow);
        other = std::move(loop.other);
    }
    if (weld.other && other.empty() && !weld.allAround) {
        // The face at the back of the wall. If that does not meet the plate, the faces have the other roles.
        for (const std::size_t wall : {1 - base, base}) {
            double nearest = 1.0e9;
            for (const auto& face : part.Faces()) {
                const Feature* feature = face != on[wall] && part.AreOnOnePiece(face, on[wall]) ? part.Find(face) : nullptr;
                if (!feature || !Lies(*features[wall], *feature)) {
                    continue;
                }
                const double distance = std::abs(feature->shape == Feature::Shape::Plane ? Dot(Sub(feature->point, features[wall]->point), feature->direction)
                                                                                         : feature->radius - features[wall]->radius);
                Joint back = withWall(FaceOf(face, part), 1 - wall);
                if (distance < nearest && !back.edges.empty()) {
                    nearest = distance;
                    other = {std::move(back)};
                }
            }
            if (!other.empty()) {
                break;
            }
        }
    }
    if (weld.arrow) {
        AddSide(*weld.arrow, arrow, false, out);
    }
    if (weld.other) {
        if (other.empty() && !weld.allAround) {
            out.problem = "There is no face for the weld on the other side";
        } else {
            // All around a solid bar, both sides are the same joint.
            AddSide(*weld.other, other, weld.staggered, out);
        }
    }
    return out;
}

} // namespace

std::optional<WeldPieces> PiecesOf(const std::string& text) {
    if (text.empty()) {
        return WeldPieces{};
    }
    Reader read(text);
    const auto first = read.Number();
    if (!first) {
        return std::nullopt;
    }
    if (read.AtEnd()) {
        return WeldPieces{*first, 0.0, 0};
    }
    if (read.Take('-')) {
        const auto pitch = read.Number();
        return pitch && read.AtEnd() && *pitch >= *first ? std::optional(WeldPieces{*first, *pitch, 0}) : std::nullopt;
    }
    if (!read.Take('x') || *first != std::floor(*first) || *first > 10000.0) {
        return std::nullopt;
    }
    const auto each = read.Number();
    if (!each || !read.Take('(')) {
        return std::nullopt;
    }
    const auto gap = read.Number();
    return gap && read.Take(')') && read.AtEnd() ? std::optional(WeldPieces{*each, *each + *gap, static_cast<int>(*first)}) : std::nullopt;
}

std::optional<Legs> LegsOf(const std::string& size, double angle) {
    Reader read(size);
    const bool isThroat = read.Take('a');
    if (!isThroat) {
        read.Take('z');
    }
    const auto first = read.Number();
    if (!first) {
        return std::nullopt;
    }
    if (isThroat) {
        const double leg = *first / std::cos(0.5 * angle);
        return read.AtEnd() ? std::optional(Legs{leg, leg}) : std::nullopt;
    }
    if (!read.Take('x')) {
        return read.AtEnd() ? std::optional(Legs{*first, *first}) : std::nullopt;
    }
    read.Take('z');
    const auto second = read.Number();
    return second && read.AtEnd() ? std::optional(Legs{*first, *second}) : std::nullopt;
}

std::optional<double> GrooveArea(const WeldSign& sign) {
    const auto depth = FirstNumber(sign.size);
    if (!depth) {
        return std::nullopt;
    }
    const double gap = FirstNumber(sign.root).value_or(0.0);
    const auto angle = FirstNumber(sign.angle);
    if (sign.kind == WeldKind::Square) {
        return gap > 0.0 ? std::optional(*depth * gap) : std::nullopt;
    }
    if (!angle || *angle >= 180.0) {
        return std::nullopt;
    }
    if (sign.kind == WeldKind::V) {
        return *depth * *depth * std::tan(*angle * kPi / 360.0) + *depth * gap;
    }
    if (sign.kind == WeldKind::Bevel && *angle < 90.0) {
        return 0.5 * *depth * *depth * std::tan(*angle * kPi / 180.0) + *depth * gap;
    }
    return std::nullopt;
}

ModelWeld WeldOf(const Weld& weld, const std::vector<Reference>& on, const PartFeatures& part) {
    ModelWeld out;
    if (on.size() != 2 || on[0].edge || on[1].edge) {
        out.problem = "Pick two faces that meet";
        return out;
    }
    try {
        return Work(weld, on, part);
    } catch (const Standard_Failure&) {
        out.problem = "The weld could not be worked out";
        return out;
    }
}

} // namespace spark3d::mbd
