#include "spark3d/kernel/solid_from_surfaces.hpp"

#include "solid_helpers.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <BOPAlgo_BuilderSolid.hxx>
#include <BOPAlgo_MakerVolume.hxx>
#include <BOPTools_AlgoTools3D.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Splitter.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepTools.hxx>
#include <BRepTopAdaptor_FClass2d.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Geom2d_Curve.hxx>
#include <Geom_ConicalSurface.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <Geom_Plane.hxx>
#include <Geom_SphericalSurface.hxx>
#include <Geom_Surface.hxx>
#include <Geom_ToroidalSurface.hxx>
#include <IntTools_Context.hxx>
#include <Message_ProgressIndicator.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_List.hxx>
#include <Precision.hxx>
#include <ShapeAnalysis_Surface.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <gp_Ax3.hxx>
#include <gp_Lin.hxx>
#include <gp_Pln.hxx>
#include <gp_Pnt2d.hxx>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <numbers>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <utility>

namespace spark3d::kernel {

namespace {

constexpr const char* kFailure = "The surfaces could not be joined to a solid";
constexpr double kPi = std::numbers::pi;
constexpr double kSmoothJoint = 0.005; // In mm. Below 0.003, narrow slivers stay between the two surfaces.

/// A flat or round face, by its numbers
struct Piece {
    GeomAbs_SurfaceType type = GeomAbs_OtherSurface;
    gp_Ax3 place;
    double radius = 0.0;
    double tube = 0.0;
    double angle = 0.0; // Of a cone, from the axis to its side
    double u0 = 0.0, u1 = 0.0, v0 = 0.0, v1 = 0.0;
    TopoDS_Face face;
    std::string name{}; // Of the surface it comes from

    [[nodiscard]] bool IsBasic() const { return type != GeomAbs_OtherSurface; }
    [[nodiscard]] gp_Lin Axis() const { return gp_Lin(place.Axis()); }
    [[nodiscard]] double Turn() const { return u1 - u0; }
};

Piece PieceOf(const TopoDS_Face& face) {
    Piece p;
    p.face = face;
    const BRepAdaptor_Surface surface(face);
    BRepTools::UVBounds(face, p.u0, p.u1, p.v0, p.v1);
    switch (surface.GetType()) {
    case GeomAbs_Plane: p.place = surface.Plane().Position(); break;
    case GeomAbs_Cylinder:
        p.place = surface.Cylinder().Position();
        p.radius = surface.Cylinder().Radius();
        break;
    case GeomAbs_Cone:
        p.place = surface.Cone().Position();
        p.radius = surface.Cone().RefRadius();
        p.angle = surface.Cone().SemiAngle();
        break;
    case GeomAbs_Sphere:
        p.place = surface.Sphere().Position();
        p.radius = surface.Sphere().Radius();
        break;
    case GeomAbs_Torus:
        p.place = surface.Torus().Position();
        p.radius = surface.Torus().MajorRadius();
        p.tube = surface.Torus().MinorRadius();
        break;
    default: return p;
    }
    p.type = surface.GetType();
    return p;
}

std::vector<Piece> PiecesOf(const std::vector<Shape>& surfaces, const std::vector<std::string>& names = {}) {
    std::vector<Piece> pieces;
    for (std::size_t k = 0; k < surfaces.size(); ++k) {
        const ShapeMap faces = SubShapes(UnwrapShape(surfaces[k]), TopAbs_FACE);
        const std::string name = k < names.size() ? names[k] : std::to_string(k + 1);
        for (int i = 1; i <= faces.Extent(); ++i) {
            pieces.push_back(PieceOf(TopoDS::Face(faces.FindKey(i))));
            pieces.back().name = i > 1 ? name + "." + std::to_string(i) : name;
        }
    }
    return pieces;
}

void Grow(Piece& p, double more) {
    const auto around = [](double& from, double& to, double by) {
        from -= by;
        to += by;
        if (to - from > 2.0 * kPi - 0.05) {
            to = from + 2.0 * kPi;
        }
    };
    switch (p.type) {
    case GeomAbs_Plane:
        p.u0 -= more;
        p.u1 += more;
        p.v0 -= more;
        p.v1 += more;
        break;
    case GeomAbs_Cylinder:
        around(p.u0, p.u1, more / p.radius);
        p.v0 -= more;
        p.v1 += more;
        break;
    case GeomAbs_Cone: {
        const double tip = -p.radius / std::sin(p.angle); // Where its V ends
        const bool isAbove = 0.5 * (p.v0 + p.v1) > tip;
        p.v0 = isAbove ? std::max(tip, p.v0 - more) : p.v0 - more;
        p.v1 = isAbove ? p.v1 + more : std::min(tip, p.v1 + more);
        const double widest = std::max(std::abs(p.radius + p.v0 * std::sin(p.angle)), std::abs(p.radius + p.v1 * std::sin(p.angle)));
        around(p.u0, p.u1, more / std::max(widest, Precision::Confusion()));
        break;
    }
    case GeomAbs_Sphere:
        around(p.u0, p.u1, more / p.radius);
        p.v0 = std::max(-0.5 * kPi, p.v0 - more / p.radius);
        p.v1 = std::min(0.5 * kPi, p.v1 + more / p.radius);
        break;
    case GeomAbs_Torus:
        around(p.u0, p.u1, more / std::max(p.radius, p.tube));
        if (p.tube < p.radius) { // One that crosses its axis stays as it is.
            around(p.v0, p.v1, more / p.tube);
        }
        break;
    default: break;
    }
}

/// The library finds the inside of a tube only when its seam lies at 0, so the frame turns to where the piece starts.
TopoDS_Face FaceOf(Piece p) {
    if (p.type != GeomAbs_Plane) {
        const bool isWhole = p.Turn() > 2.0 * kPi - 1.0e-9;
        p.place.Rotate(p.place.Axis(), p.place.Direct() ? p.u0 : -p.u0);
        p.u1 = isWhole ? 2.0 * kPi : p.Turn();
        p.u0 = 0.0;
        if (p.type == GeomAbs_Torus && p.v1 - p.v0 > 2.0 * kPi - 1.0e-9) {
            p.v0 = 0.0;
            p.v1 = 2.0 * kPi;
        }
    }
    Handle(Geom_Surface) surface;
    switch (p.type) {
    case GeomAbs_Plane: surface = new Geom_Plane(p.place); break;
    case GeomAbs_Cylinder: surface = new Geom_CylindricalSurface(p.place, p.radius); break;
    case GeomAbs_Cone: surface = new Geom_ConicalSurface(p.place, p.angle, p.radius); break;
    case GeomAbs_Sphere: surface = new Geom_SphericalSurface(p.place, p.radius); break;
    case GeomAbs_Torus: surface = new Geom_ToroidalSurface(p.place, p.radius, p.tube); break;
    default: return p.face;
    }
    const BRepBuilderAPI_MakeFace made(surface, p.u0, p.u1, p.v0, p.v1, Precision::Confusion());
    return made.IsDone() ? TopoDS::Face(const_cast<BRepBuilderAPI_MakeFace&>(made).Shape()) : p.face;
}

gp_Pnt Corner(const Piece& p, double u, double v) {
    return p.place.Location().Translated(gp_Vec(p.place.XDirection()) * u + gp_Vec(p.place.YDirection()) * v);
}

gp_Pnt OnAxis(const Piece& p, double along) { return p.place.Location().Translated(gp_Vec(p.place.Direction()) * along); }

/// Where the tip of a cone is.
gp_Pnt TipOf(const Piece& p) { return OnAxis(p, -p.radius / std::tan(p.angle)); }

/// Whether `b` lies on the surface of `a`, everywhere closer than `near`.
bool IsSameSurface(const Piece& a, const Piece& b, double nearBy) {
    if (a.type != b.type || !a.IsBasic()) {
        return false;
    }
    const gp_Lin axis = a.Axis();
    switch (a.type) {
    case GeomAbs_Plane: {
        const gp_Pln plane(a.place);
        for (const double u : {b.u0, b.u1}) {
            for (const double v : {b.v0, b.v1}) {
                if (plane.Distance(Corner(b, u, v)) > nearBy) {
                    return false;
                }
            }
        }
        return true;
    }
    case GeomAbs_Cylinder:
        return std::abs(a.radius - b.radius) < nearBy && axis.Distance(OnAxis(b, b.v0)) < nearBy && axis.Distance(OnAxis(b, b.v1)) < nearBy;
    case GeomAbs_Cone: {
        const double reach = std::max(std::abs(b.v0), std::abs(b.v1));
        const bool isTurned = a.place.Direction().Dot(b.place.Direction()) * a.angle * b.angle < 0.0;
        return !isTurned && TipOf(a).Distance(TipOf(b)) < nearBy && std::abs(std::abs(a.angle) - std::abs(b.angle)) * reach < nearBy &&
               axis.Distance(OnAxis(b, reach)) < nearBy;
    }
    case GeomAbs_Sphere: return std::abs(a.radius - b.radius) < nearBy && a.place.Location().Distance(b.place.Location()) < nearBy;
    case GeomAbs_Torus:
        return std::abs(a.radius - b.radius) < nearBy && std::abs(a.tube - b.tube) < nearBy &&
               a.place.Location().Distance(b.place.Location()) < nearBy && axis.Distance(OnAxis(b, b.radius)) < nearBy;
    default: return false;
    }
}

bool Overlap(double from, double to, double otherFrom, double otherTo) { return from <= otherTo && otherFrom <= to; }

/// Lets `a` cover `b` too, when they touch. A round one becomes a full turn.
bool Absorb(Piece& a, const Piece& b) {
    double v0 = b.v0, v1 = b.v1;
    if (a.type == GeomAbs_Plane) {
        double u0 = Precision::Infinite(), u1 = -u0;
        v0 = u0;
        v1 = u1;
        for (const double u : {b.u0, b.u1}) {
            for (const double v : {b.v0, b.v1}) {
                const gp_Vec to(a.place.Location(), Corner(b, u, v));
                u0 = std::min(u0, to.Dot(gp_Vec(a.place.XDirection())));
                u1 = std::max(u1, to.Dot(gp_Vec(a.place.XDirection())));
                v0 = std::min(v0, to.Dot(gp_Vec(a.place.YDirection())));
                v1 = std::max(v1, to.Dot(gp_Vec(a.place.YDirection())));
            }
        }
        if (!Overlap(a.u0, a.u1, u0, u1) || !Overlap(a.v0, a.v1, v0, v1)) {
            return false;
        }
        a.u0 = std::min(a.u0, u0);
        a.u1 = std::max(a.u1, u1);
        a.v0 = std::min(a.v0, v0);
        a.v1 = std::max(a.v1, v1);
        return true;
    }
    if (a.type == GeomAbs_Sphere) {
        a.v0 = -0.5 * kPi;
        a.v1 = 0.5 * kPi;
    } else if (a.type == GeomAbs_Torus) {
        if (a.tube >= a.radius) {
            return false;
        }
        a.v1 = a.v0 + 2.0 * kPi;
    } else {
        const auto along = [&a](const gp_Pnt& p) { return gp_Vec(a.place.Location(), p).Dot(gp_Vec(a.place.Direction())); };
        const double slope = a.type == GeomAbs_Cone ? std::cos(a.angle) : 1.0;
        const double slopeOfB = b.type == GeomAbs_Cone ? std::cos(b.angle) : 1.0;
        v0 = along(OnAxis(b, b.v0 * slopeOfB)) / slope;
        v1 = along(OnAxis(b, b.v1 * slopeOfB)) / slope;
        if (v0 > v1) {
            std::swap(v0, v1);
        }
        if (!Overlap(a.v0, a.v1, v0, v1)) {
            return false;
        }
        a.v0 = std::min(a.v0, v0);
        a.v1 = std::max(a.v1, v1);
    }
    a.u1 = a.u0 + 2.0 * kPi;
    return true;
}

std::vector<Piece> Gathered(std::vector<Piece> pieces, double tolerance) {
    // The largest first, because their places are known best
    std::stable_sort(pieces.begin(), pieces.end(), [](const Piece& a, const Piece& b) { return a.Turn() * (a.v1 - a.v0) > b.Turn() * (b.v1 - b.v0); });
    for (bool isChanged = true; isChanged;) {
        isChanged = false;
        for (std::size_t i = 0; i < pieces.size(); ++i) {
            for (std::size_t k = pieces.size() - 1; k > i; --k) {
                if (IsSameSurface(pieces[i], pieces[k], tolerance) && Absorb(pieces[i], pieces[k])) {
                    pieces[i].name = std::min(pieces[i].name, pieces[k].name); // Whichever of them is larger now
                    pieces.erase(pieces.begin() + static_cast<std::ptrdiff_t>(k));
                    isChanged = true;
                }
            }
        }
    }
    return pieces;
}

/// The way from the axis of a cylinder, or from the middle of the tube of a ring, to where `other` touches it, as an
/// angle in degrees of its U or V. Nothing when it doesn't touch.
std::optional<double> TouchesAt(const Piece& round, const Piece& other, double nearBy) {
    constexpr double kAligned = 0.05; // About 3 degrees
    const gp_Dir axis = round.place.Direction(), way = other.place.Direction();
    const gp_Pnt middle = OnAxis(round, round.type == GeomAbs_Cylinder ? 0.5 * (round.v0 + round.v1) : 0.0);
    if (round.type == GeomAbs_Cylinder) {
        gp_Vec to;
        if (other.type == GeomAbs_Plane && std::abs(axis.Dot(way)) < kAligned) {
            to = gp_Vec(way) * gp_Vec(middle, other.place.Location()).Dot(gp_Vec(way));
        } else if (other.type == GeomAbs_Cylinder && axis.IsParallel(way, kAligned)) {
            const gp_Vec between(middle, other.place.Location());
            const gp_Vec across = between - gp_Vec(way) * between.Dot(gp_Vec(way));
            const double apart = across.Magnitude();
            if (apart < 1.0e-9) {
                return std::nullopt;
            }
            // Backwards when the rounding lies inside of the other one
            to = across * ((apart - other.radius) / apart);
        } else {
            return std::nullopt;
        }
        if (std::abs(to.Magnitude() - round.radius) > nearBy) {
            return std::nullopt;
        }
        return std::atan2(to.Dot(gp_Vec(round.place.YDirection())), to.Dot(gp_Vec(round.place.XDirection())));
    }
    // A ring and what turns around the same axis, both cut through at the axis: the line of the other one is
    // `out` * across + `up` * along = `at`.
    double out = 0.0, up = 0.0, at = 0.0;
    if (other.type == GeomAbs_Plane) {
        if (!axis.IsParallel(way, kAligned)) {
            return std::nullopt;
        }
        up = 1.0;
        at = gp_Vec(middle, other.place.Location()).Dot(gp_Vec(axis));
    } else if (other.type == GeomAbs_Cylinder || other.type == GeomAbs_Cone) {
        if (!axis.IsParallel(way, kAligned) || other.Axis().Distance(middle) > nearBy) {
            return std::nullopt;
        }
        if (other.type == GeomAbs_Cylinder) {
            out = 1.0;
            at = other.radius;
        } else {
            const double side = axis.Dot(way) > 0.0 ? other.angle : -other.angle;
            out = std::cos(side);
            up = -std::sin(side);
            at = up * gp_Vec(middle, TipOf(other)).Dot(gp_Vec(axis));
        }
    } else {
        return std::nullopt;
    }
    const double away = at - out * round.radius;
    if (std::abs(std::abs(away) - round.tube) > nearBy) {
        return std::nullopt;
    }
    return std::atan2(up * away, out * away);
}

double Remainder(double angle) { return std::remainder(angle, 2.0 * kPi); }

double DistanceBetween(const TopoDS_Shape& a, const TopoDS_Shape& b) {
    BRepExtrema_DistShapeShape distance(a, b);
    return distance.IsDone() ? distance.Value() : Precision::Infinite();
}

/// Where two flat or round pieces meet beside a rounding, how far the sharp edge may lie away from it
double ReachOf(double radius, double between) {
    return radius * (1.0 / std::max(0.2, std::cos(0.5 * between)) - 1.0);
}

/// Stops a long calculation of the library.
class Stopper : public Message_ProgressIndicator {
public:
    explicit Stopper(const std::atomic<bool>* stop) : stop_(stop) {}
    bool UserBreak() override { return stop_ && *stop_; }

protected:
    void Show(const Message_ProgressScope&, bool) override {}

private:
    const std::atomic<bool>* stop_;
};

/// One solid from neighbors that share their faces. Uniting them would calculate again where they meet, which
/// often fails with very narrow ones.
Shape Outside(const std::vector<TopoDS_Shape>& solids) {
    ShapeMap once;
    for (const auto& solid : solids) {
        for (TopExp_Explorer it(solid, TopAbs_FACE); it.More(); it.Next()) {
            if (!once.RemoveKey(it.Current())) { // Between two of them, a face appears twice.
                once.Add(it.Current());
            }
        }
    }
    NCollection_List<TopoDS_Shape> faces;
    for (int i = 1; i <= once.Extent(); ++i) {
        faces.Append(once.FindKey(i));
    }
    BOPAlgo_BuilderSolid builder;
    builder.SetShapes(faces);
    builder.Perform();
    if (builder.HasErrors() || builder.Areas().IsEmpty()) {
        return {};
    }
    TopoDS_Shape made = builder.Areas().First();
    if (builder.Areas().Size() > 1) {
        TopoDS_Compound all;
        BRep_Builder().MakeCompound(all);
        for (const auto& area : builder.Areas()) {
            BRep_Builder().Add(all, area);
        }
        made = all;
    }
    // A surface that ends inside another one leaves lines there that divide nothing.
    BRepTools::RemoveInternals(made, true);
    ShapeUpgrade_UnifySameDomain unify(made, true, true, false);
    unify.Build();
    for (const auto& shape : {unify.Shape(), made}) {
        if (!shape.IsNull() && BRepCheck_Analyzer(shape).IsValid()) {
            return WrapShape(shape);
        }
    }
    return {};
}

/// One name for each item. Items with the same name get what is beside them added, and then a number by their place.
std::vector<std::string> Unique(const std::vector<std::string>& names, const std::vector<std::string>& beside, const std::vector<gp_Pnt>& places) {
    std::vector<std::string> out = names;
    std::map<std::string, std::vector<std::size_t>> alike;
    for (std::size_t i = 0; i < names.size(); ++i) {
        alike[names[i]].push_back(i);
    }
    std::map<std::string, std::vector<std::size_t>> still;
    for (const auto& [name, items] : alike) {
        for (const std::size_t i : items) {
            out[i] = items.size() > 1 ? name + "(" + beside[i] + ")" : name;
            still[out[i]].push_back(i);
        }
    }
    for (auto& [name, items] : still) {
        const auto key = [&places](std::size_t i) { return std::tuple(places[i].X(), places[i].Y(), places[i].Z()); };
        std::stable_sort(items.begin(), items.end(), [&key](std::size_t a, std::size_t b) { return key(a) < key(b); });
        for (std::size_t k = 1; k < items.size(); ++k) {
            out[items[k]] = name + "#" + std::to_string(k + 1);
        }
    }
    return out;
}

std::string Listed(const std::set<std::string>& names) {
    std::string text;
    for (const auto& name : names) {
        text += (text.empty() ? "" : "-") + name;
    }
    return text;
}

const Piece* SourceOf(const TopoDS_Face& face, const Piece& own, const std::vector<Piece>& pieces) {
    const auto from = std::find_if(pieces.begin(), pieces.end(), [&](const Piece& p) {
        return p.IsBasic() ? IsSameSurface(p, own, 1.0e-4) : BRep_Tool::Surface(p.face) == BRep_Tool::Surface(face);
    });
    return from != pieces.end() ? &*from : nullptr;
}

/// On which side of its surface the solid of a face lies. The answer depends only on the surface, not on its frame.
bool IsBehind(const TopoDS_Face& face, const Piece& own) {
    const BRepAdaptor_Surface surface(face);
    gp_Pnt at;
    gp_Vec alongU, alongV;
    surface.D1(0.5 * (own.u0 + own.u1), 0.5 * (own.v0 + own.v1), at, alongU, alongV);
    gp_Vec out = alongU.Crossed(alongV);
    if (face.Orientation() == TopAbs_REVERSED) {
        out.Reverse();
    }
    gp_Vec ahead(own.place.Direction());
    if (own.type == GeomAbs_Plane || !own.IsBasic()) {
        for (const double c : {ahead.X(), ahead.Y(), ahead.Z()}) {
            if (std::abs(c) > 0.5) { // One of the three is always larger than that.
                ahead = c < 0.0 ? ahead.Reversed() : ahead;
                break;
            }
        }
    } else if (own.type == GeomAbs_Sphere) {
        ahead = gp_Vec(own.place.Location(), at);
    } else {
        const gp_Vec to(own.place.Location(), at);
        ahead = to - gp_Vec(own.place.Direction()) * to.Dot(gp_Vec(own.place.Direction()));
        if (own.type == GeomAbs_Torus && ahead.Magnitude() > Precision::Confusion()) {
            ahead = to - ahead.Normalized() * own.radius;
        }
    }
    return out.Dot(ahead) > 0.0;
}

/// The key of a closed space in `KnownSpaces`. Nothing when a side of it can't be told.
std::optional<std::uint64_t> KeyOf(const TopoDS_Shape& space, const std::vector<Piece>& pieces) {
    std::set<std::string> sides;
    for (TopExp_Explorer it(space, TopAbs_FACE); it.More(); it.Next()) {
        const TopoDS_Face face = TopoDS::Face(it.Current());
        const Piece own = PieceOf(face);
        const Piece* const from = SourceOf(face, own, pieces);
        if (!from) {
            return std::nullopt;
        }
        sides.insert(from->name + (IsBehind(face, own) ? "<" : ">"));
    }
    std::uint64_t key = 14695981039346656037ULL; // FNV-1a, because std::hash differs between computers
    for (const char c : Listed(sides)) {
        key = (key ^ static_cast<unsigned char>(c)) * 1099511628211ULL;
    }
    return key;
}

void NameItemsAs(Joined& joined, std::vector<std::string> faceNames) {
    using Owners = NCollection_IndexedDataMap<TopoDS_Shape, NCollection_List<TopoDS_Shape>, TopTools_ShapeMapHasher>;
    const TopoDS_Shape& solid = UnwrapShape(joined.shape);
    const ShapeMap faces = SubShapes(solid, TopAbs_FACE), edges = SubShapes(solid, TopAbs_EDGE);
    std::vector<std::string> besideFaces, edgeNames, besideEdges;
    std::vector<gp_Pnt> facePlaces, edgePlaces;
    faceNames.resize(static_cast<std::size_t>(faces.Extent()), "other");
    for (int i = 1; i <= faces.Extent(); ++i) {
        const TopoDS_Face face = TopoDS::Face(faces.FindKey(i));
        const Piece own = PieceOf(face);
        const BRepAdaptor_Surface surface(face);
        facePlaces.push_back(surface.Value(0.5 * (own.u0 + own.u1), 0.5 * (own.v0 + own.v1)));
    }
    const auto namesAt = [&](const Owners& owners, const TopoDS_Shape& item) {
        std::set<std::string> names;
        if (const auto* found = owners.Seek(item)) {
            for (const auto& face : *found) {
                names.insert(faceNames[static_cast<std::size_t>(faces.FindIndex(face)) - 1]);
            }
        }
        return names;
    };
    Owners ofEdge, ofCorner;
    TopExp::MapShapesAndAncestors(solid, TopAbs_EDGE, TopAbs_FACE, ofEdge);
    TopExp::MapShapesAndAncestors(solid, TopAbs_VERTEX, TopAbs_FACE, ofCorner);
    for (int i = 1; i <= edges.Extent(); ++i) {
        const TopoDS_Edge edge = TopoDS::Edge(edges.FindKey(i));
        const auto sides = namesAt(ofEdge, edge);
        std::set<std::string> ends;
        for (TopExp_Explorer it(edge, TopAbs_VERTEX); it.More(); it.Next()) {
            ends.merge(namesAt(ofCorner, it.Current()));
        }
        for (const auto& side : sides) {
            ends.erase(side);
        }
        edgeNames.push_back(Listed(sides));
        besideEdges.push_back(Listed(ends));
        if (BRep_Tool::Degenerated(edge)) {
            edgePlaces.push_back(BRep_Tool::Pnt(TopExp::FirstVertex(edge)));
        } else {
            const BRepAdaptor_Curve curve(edge);
            edgePlaces.push_back(curve.Value(0.5 * (curve.FirstParameter() + curve.LastParameter())));
        }
    }
    for (int i = 1; i <= faces.Extent(); ++i) {
        std::set<std::string> neighbors;
        for (TopExp_Explorer it(faces.FindKey(i), TopAbs_EDGE); it.More(); it.Next()) {
            neighbors.merge(namesAt(ofEdge, it.Current()));
        }
        neighbors.erase(faceNames[static_cast<std::size_t>(i) - 1]);
        besideFaces.push_back(Listed(neighbors));
    }
    joined.faceNames = Unique(faceNames, besideFaces, facePlaces);
    joined.edgeNames = Unique(edgeNames, besideEdges, edgePlaces);
}

void NameItems(Joined& joined, const std::vector<Piece>& pieces) {
    const ShapeMap faces = SubShapes(UnwrapShape(joined.shape), TopAbs_FACE);
    std::vector<std::string> names;
    for (int i = 1; i <= faces.Extent(); ++i) {
        const TopoDS_Face face = TopoDS::Face(faces.FindKey(i));
        const Piece* const from = SourceOf(face, PieceOf(face), pieces);
        names.push_back(from ? from->name : "other");
    }
    NameItemsAs(joined, std::move(names));
}

/// The edges of a freeform face at which it runs into a basic surface without a bend.
std::vector<TopoDS_Shape> SmoothEdges(const TopoDS_Face& freeform, const TopoDS_Face& basic) {
    std::vector<TopoDS_Shape> edges;
    const BRepAdaptor_Surface own(freeform);
    const occ::handle<Geom_Surface> other = BRep_Tool::Surface(basic);
    ShapeAnalysis_Surface on(other);
    for (TopExp_Explorer it(freeform, TopAbs_EDGE); it.More(); it.Next()) {
        const TopoDS_Edge& edge = TopoDS::Edge(it.Current());
        double from = 0.0, to = 0.0;
        const auto line = BRep_Tool::CurveOnSurface(edge, freeform, from, to);
        if (line.IsNull()) {
            continue;
        }
        constexpr int kPlaces = 16;
        bool isSmooth = true;
        for (int i = 0; i <= kPlaces && isSmooth; ++i) {
            const gp_Pnt2d at = line->Value(from + (to - from) * i / kPlaces);
            gp_Pnt p, q;
            gp_Vec u, v, s, t;
            own.D1(at.X(), at.Y(), p, u, v);
            const gp_Pnt2d foot = on.ValueOfUV(p, Precision::Confusion());
            other->D1(foot.X(), foot.Y(), q, s, t);
            const gp_Vec a = u.Crossed(v), b = s.Crossed(t);
            constexpr double kAlike = 0.9995; // 1.8 degrees
            isSmooth = p.Distance(q) < 2.0 * kSmoothJoint && std::abs(a.Dot(b)) > kAlike * a.Magnitude() * b.Magnitude();
        }
        if (isSmooth) {
            edges.push_back(edge);
        }
    }
    return edges;
}

/// A place inside a face
std::optional<gp_Pnt> PlaceIn(const TopoDS_Face& face) {
    gp_Pnt place;
    gp_Pnt2d at;
    if (BOPTools_AlgoTools3D::PointInFace(face, place, at, new IntTools_Context) != 0) {
        return std::nullopt;
    }
    return place;
}

/// The parts of a basic face that stay where freeform faces run into it. What lies behind them would only cover them.
std::vector<TopoDS_Shape> WithoutCovered(const TopoDS_Face& face, const std::vector<Piece>& pieces) {
    std::vector<TopoDS_Shape> parts{face};
    for (const auto& piece : pieces) {
        if (piece.IsBasic()) {
            continue;
        }
        const auto edges = SmoothEdges(piece.face, face);
        if (edges.empty()) {
            continue;
        }
        NCollection_List<TopoDS_Shape> arguments, tools;
        for (const auto& part : parts) {
            arguments.Append(part);
        }
        for (const auto& edge : edges) {
            tools.Append(edge);
        }
        BRepAlgoAPI_Splitter splitter;
        splitter.SetArguments(arguments);
        splitter.SetTools(tools);
        splitter.SetFuzzyValue(2.0 * kSmoothJoint);
        splitter.Build();
        if (!splitter.IsDone() || splitter.HasErrors()) {
            continue;
        }
        const ShapeMap faces = SubShapes(splitter.Shape(), TopAbs_FACE);
        if (faces.Extent() <= static_cast<int>(parts.size())) {
            continue; // The edges don't go around anything.
        }
        BRepTopAdaptor_FClass2d inside(piece.face, Precision::PConfusion());
        ShapeAnalysis_Surface surface(BRep_Tool::Surface(piece.face));
        std::vector<TopoDS_Shape> kept;
        for (int i = 1; i <= faces.Extent(); ++i) {
            const auto place = PlaceIn(TopoDS::Face(faces(i)));
            if (!place || inside.Perform(surface.ValueOfUV(*place, Precision::Confusion())) != TopAbs_IN) {
                kept.push_back(faces(i));
            }
        }
        if (!kept.empty()) {
            parts = std::move(kept);
        }
    }
    return parts;
}

double VolumeOf(const Shape& shape) {
    const auto volume = KernelAdapter::ComputeVolume(shape);
    return volume ? std::abs(volume.value) : 0.0;
}

} // namespace

void NameBySurfaces(Joined& joined, std::vector<std::string> surfaceOfFace) { NameItemsAs(joined, std::move(surfaceOfFace)); }

Result<Joined> JoinSurfaces(const std::vector<Shape>& surfaces, const JoinSpec& spec, const std::function<double(const Shape&)>& shareInside,
                            const std::atomic<bool>* stop) {
    using Out = Result<Joined>;
    return Guarded(kFailure, [&]() -> Out {
        auto pieces = PiecesOf(surfaces, spec.names);
        for (auto& piece : pieces) {
            Grow(piece, spec.extend);
        }
        pieces = Gathered(std::move(pieces), std::max(spec.tolerance, Precision::Confusion()));
        NCollection_List<TopoDS_Shape> arguments;
        for (const auto& piece : pieces) {
            if (!piece.IsBasic()) {
                arguments.Append(piece.face);
                continue;
            }
            for (const auto& part : WithoutCovered(FaceOf(piece), pieces)) {
                arguments.Append(part);
            }
        }
        if (arguments.Size() < 1) {
            return Out::Failure("Select the surfaces that enclose the solid");
        }
        // A freeform surface that runs smoothly into another one lies on it for a while, but only nearly. That can also fail
        // where it does not matter, on parts with fine detail.
        const bool isFree = std::any_of(pieces.begin(), pieces.end(), [](const Piece& piece) { return !piece.IsBasic(); });
        const Handle(Stopper) stopper = new Stopper(stop);
        TopoDS_Shape closed;
        for (const double nearly : isFree ? std::vector<double>{kSmoothJoint, 0.0} : std::vector<double>{0.0}) {
            BOPAlgo_MakerVolume maker;
            maker.SetArguments(arguments);
            maker.SetIntersect(true);
            maker.SetAvoidInternalShapes(true);
            maker.SetRunParallel(true);
            maker.SetFuzzyValue(nearly);
            maker.Perform(stopper->Start());
            if (stop && *stop) {
                return Out::Failure("Cancelled");
            }
            if (!maker.HasErrors()) {
                closed = maker.Shape();
                break;
            }
        }
        if (closed.IsNull()) {
            return Out::Failure(kFailure);
        }
        Joined joined;
        std::vector<TopoDS_Shape> kept;
        std::set<std::uint64_t> unclear; // Two spaces with one key, of which only one belongs to the part
        const ShapeMap spaces = SubShapes(closed, TopAbs_SOLID);
        for (int i = 1; i <= spaces.Extent(); ++i) {
            if (stop && *stop) {
                return Out::Failure("Cancelled");
            }
            const Shape space = WrapShape(spaces.FindKey(i));
            const auto key = KeyOf(spaces.FindKey(i), pieces);
            const auto known = key ? spec.known.find(*key) : spec.known.end();
            const double share = known != spec.known.end() ? (known->second ? 1.0 : 0.0) : std::clamp(shareInside(space), 0.0, 1.0);
            if (key && !joined.spaces.emplace(*key, share > 0.5).second && joined.spaces.at(*key) != (share > 0.5)) {
                unclear.insert(*key);
            }
            const double volume = VolumeOf(space);
            joined.doubtful += std::min(share, 1.0 - share) * volume;
            joined.covered += share * volume;
            if (share > 0.5) {
                kept.push_back(spaces.FindKey(i));
            }
        }
        for (const auto key : unclear) {
            joined.spaces.erase(key);
        }
        if (kept.empty()) {
            return Out::Failure("The surfaces do not close. A side of the part has no surface, or they are too short to meet");
        }
        joined.shape = Outside(kept);
        if (joined.shape.IsNull()) {
            return Out::Failure(kFailure);
        }
        joined.volume = VolumeOf(joined.shape);
        NameItems(joined, pieces);
        return Out::Success(std::move(joined));
    });
}

Result<std::vector<Rounding>> FindRoundings(const std::vector<Shape>& surfaces, double tolerance) {
    using Out = Result<std::vector<Rounding>>;
    return Guarded("The roundings could not be found", [&]() -> Out {
        std::vector<std::optional<Piece>> pieces;
        for (const auto& each : surfaces) {
            const auto found = PiecesOf({each});
            pieces.push_back(found.size() == 1 && found.front().IsBasic() ? std::optional(found.front()) : std::nullopt);
        }
        constexpr double kMostTurn = 175.0 * kPi / 180.0;
        constexpr double kNearEnd = 25.0 * kPi / 180.0; // The scan of a rounding seldom ends right where it should.
        std::vector<Rounding> roundings;
        for (std::size_t i = 0; i < pieces.size(); ++i) {
            if (!pieces[i]) {
                continue;
            }
            const Piece& p = *pieces[i];
            const bool isRing = p.type == GeomAbs_Torus;
            const double radius = isRing ? p.tube : p.radius;
            const double nearBy = 3.0 * tolerance + 0.05 * radius;
            if (p.type == GeomAbs_Sphere) {
                std::vector<gp_Dir> sides;
                for (const auto& other : pieces) {
                    if (other && other->type == GeomAbs_Plane && std::abs(gp_Pln(other->place).Distance(p.place.Location()) - radius) < nearBy &&
                        DistanceBetween(p.face, other->face) < radius + nearBy &&
                        std::none_of(sides.begin(), sides.end(), [&](const gp_Dir& side) { return side.IsParallel(other->place.Direction(), 0.1); })) {
                        sides.push_back(other->place.Direction());
                    }
                }
                if (sides.size() >= 2 && p.v1 - p.v0 < 0.6 * kPi) {
                    roundings.push_back({static_cast<int>(i), -1, -1, radius});
                }
                continue;
            }
            const double from = isRing ? p.v0 : p.u0, to = isRing ? p.v1 : p.u1;
            if ((p.type != GeomAbs_Cylinder && !isRing) || to - from > kMostTurn) {
                continue;
            }
            // The best neighbor at either end
            int ends[2] = {-1, -1};
            double angles[2] = {0.0, 0.0};
            double least[2] = {radius + nearBy, radius + nearBy};
            for (std::size_t k = 0; k < pieces.size(); ++k) {
                if (k == i || !pieces[k]) {
                    continue;
                }
                const auto at = TouchesAt(p, *pieces[k], nearBy);
                if (!at) {
                    continue;
                }
                for (int end = 0; end < 2; ++end) {
                    if (std::abs(Remainder(*at - (end == 0 ? from : to))) > kNearEnd) {
                        continue;
                    }
                    if (const double apart = DistanceBetween(p.face, pieces[k]->face); apart < least[end]) {
                        least[end] = apart;
                        ends[end] = static_cast<int>(k);
                        angles[end] = *at;
                    }
                }
            }
            const double between = std::abs(Remainder(angles[1] - angles[0]));
            if (ends[0] >= 0 && ends[1] >= 0 && ends[0] != ends[1] && between > 0.1 && between < kMostTurn) {
                roundings.push_back({static_cast<int>(i), ends[0], ends[1], radius});
            }
        }
        return Out::Success(std::move(roundings));
    });
}

Result<std::vector<int>> EdgesOfRounding(const Shape& solid, const std::vector<Shape>& surfaces, const Rounding& rounding, double tolerance) {
    using Out = Result<std::vector<int>>;
    return Guarded("The edges of the rounding could not be found", [&]() -> Out {
        std::vector<int> edges;
        const auto pieceAt = [&](int i) {
            const auto found = i >= 0 && i < static_cast<int>(surfaces.size()) ? PiecesOf({surfaces[static_cast<std::size_t>(i)]}) : std::vector<Piece>{};
            return found.size() == 1 ? std::optional(found.front()) : std::nullopt;
        };
        const auto round = pieceAt(rounding.surface), first = pieceAt(rounding.first), second = pieceAt(rounding.second);
        if (!round || !first || !second) {
            return Out::Success(std::move(edges));
        }
        const double nearBy = 3.0 * tolerance + 0.05 * rounding.radius;
        const auto a = TouchesAt(*round, *first, nearBy), b = TouchesAt(*round, *second, nearBy);
        const double reach = nearBy + ReachOf(rounding.radius, a && b ? std::abs(Remainder(*a - *b)) : 0.5 * kPi);
        NCollection_IndexedDataMap<TopoDS_Shape, NCollection_List<TopoDS_Shape>, TopTools_ShapeMapHasher> owners;
        TopExp::MapShapesAndAncestors(UnwrapShape(solid), TopAbs_EDGE, TopAbs_FACE, owners);
        const ShapeMap all = SubShapes(UnwrapShape(solid), TopAbs_EDGE);
        for (int i = 1; i <= all.Extent(); ++i) {
            const TopoDS_Edge edge = TopoDS::Edge(all.FindKey(i));
            const auto* sides = owners.Seek(edge);
            if (!sides || sides->Size() != 2) {
                continue;
            }
            const Piece one = PieceOf(TopoDS::Face(sides->First())), other = PieceOf(TopoDS::Face(sides->Last()));
            const double same = 3.0 * std::max(tolerance, 1.0e-6);
            if (!((IsSameSurface(*first, one, same) && IsSameSurface(*second, other, same)) ||
                  (IsSameSurface(*first, other, same) && IsSameSurface(*second, one, same)))) {
                continue;
            }
            const BRepAdaptor_Curve curve(edge);
            constexpr int kPlaces = 9;
            for (int k = 0; k < kPlaces; ++k) {
                const double t = curve.FirstParameter() + (curve.LastParameter() - curve.FirstParameter()) * (k + 0.5) / kPlaces;
                if (DistanceBetween(BRepBuilderAPI_MakeVertex(curve.Value(t)).Shape(), round->face) < reach) {
                    edges.push_back(i - 1);
                    break;
                }
            }
        }
        return Out::Success(std::move(edges));
    });
}

} // namespace spark3d::kernel
