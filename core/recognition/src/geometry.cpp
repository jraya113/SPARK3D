#include "geometry.hpp"

#include "spark3d/kernel/mass_properties.hpp"
#include <BRepAdaptor_Curve.hxx>
#include <gp_Pnt2d.hxx>
#include <TopoDS_Face.hxx>
#include <ElSLib.hxx>
#include <Extrema_GenLocateExtPS.hxx>
#include <BRepTopAdaptor_FClass2d.hxx>
#include <BRepTools.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Defeaturing.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepLib.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRep_Builder.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <GProp_PrincipalProps.hxx>
#include <Message_ProgressIndicator.hxx>
#include <Message_ProgressScope.hxx>
#include <NCollection_List.hxx>
#include <ShapeFix_Shape.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <Precision.hxx>
#include <TopExp.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Solid.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <optional>
#include <cmath>
#include <deque>
#include <functional>
#include <utility>

namespace spark3d::recognition {

namespace {

TopoDS_Shape CopyOf(const TopoDS_Shape& shape) {
    return BRepBuilderAPI_Copy(shape).Shape();
}

TopoDS_Shape Unified(const TopoDS_Shape& shape) {
    ShapeUpgrade_UnifySameDomain unify(shape, true, true, false);
    unify.SetLinearTolerance(1.0e-5); // Halves of one hole can lie on slightly different cylinders.
    unify.SetAngularTolerance(1.0e-6);
    unify.Build();
    return unify.Shape();
}

thread_local const std::function<bool()>* isOver = nullptr;

/// Holds the question itself, because the algorithms also ask from threads of their own.
class UntilOver : public Message_ProgressIndicator {
public:
    explicit UntilOver(const std::function<bool()>& over) : over_(over) {}

protected:
    bool UserBreak() override { return over_(); }
    void Show(const Message_ProgressScope& /*scope*/, const bool /*isForced*/) override {}

private:
    const std::function<bool()>& over_;
};

/// Runs an algorithm until it is done, or until the time is up. False when it was stopped.
template <typename Algorithm>
bool BuildInTime(Algorithm& algorithm) {
    if (isOver == nullptr) {
        algorithm.Build();
        return true;
    }
    const occ::handle<UntilOver> progress = new UntilOver(*isOver);
    algorithm.Build(progress->Start());
    return !(*isOver)();
}

template <typename Algorithm>
TopoDS_Shape RunBoolean(const TopoDS_Shape& a, const TopoDS_Shape& b) {
    return Try(TopoDS_Shape(), [&]() -> TopoDS_Shape {
        // The algorithm writes to its inputs, so it gets copies.
        NCollection_List<TopoDS_Shape> objects;
        objects.Append(CopyOf(a));
        NCollection_List<TopoDS_Shape> tools;
        tools.Append(CopyOf(b));
        Algorithm algorithm;
        algorithm.SetArguments(objects);
        algorithm.SetTools(tools);
        return BuildInTime(algorithm) && algorithm.IsDone() ? algorithm.Shape() : TopoDS_Shape();
    });
}

// Without a tolerance, Open CASCADE is off by up to one in a thousand on faces with spline edges.
constexpr double kMassTolerance = 1.0e-7;

/// The results for the shapes that were measured last. The search asks for the same solid again and again, and with
/// free-form faces each answer takes up to half a second. Nothing here changes a shape once it was measured.
template <typename Answer>
class Measured {
public:
    template <typename Measure>
    Answer For(const TopoDS_Shape& shape, double tolerance, const Measure& measure) {
        const auto known = std::find_if(entries_.begin(), entries_.end(), [&](const Entry& each) {
            return each.tolerance == tolerance && each.shape.IsEqual(shape);
        });
        if (known != entries_.end()) {
            return known->answer;
        }
        if (entries_.size() >= kMost) {
            entries_.pop_front();
        }
        entries_.push_back({shape, tolerance, measure()});
        return entries_.back().answer;
    }

private:
    static constexpr std::size_t kMost = 12;
    struct Entry {
        TopoDS_Shape shape;
        double tolerance;
        Answer answer;
    };
    std::deque<Entry> entries_;
};

GProp_GProps VolumeWithin(const TopoDS_Shape& shape, double tolerance) {
    thread_local Measured<GProp_GProps> measured;
    return measured.For(shape, tolerance, [&] { return kernel::VolumeProperties(shape, tolerance); });
}

struct Mass {
    double volume = 0.0;
    double area = 0.0;
    gp_Pnt center;
    double inertia[3] = {0.0, 0.0, 0.0};
};
Mass MassOf(const TopoDS_Shape& shape, double tolerance) {
    const GProp_GProps volume = VolumeWithin(shape, tolerance);
    Mass mass;
    mass.volume = volume.Mass();
    mass.area = AreaOf(shape);
    mass.center = volume.CentreOfMass();
    volume.PrincipalProperties().Moments(mass.inertia[0], mass.inertia[1], mass.inertia[2]);
    std::sort(std::begin(mass.inertia), std::end(mass.inertia));
    return mass;
}

} // namespace

kernel::Vec3 ToVec(const gp_Pnt& p) {
    return {p.X(), p.Y(), p.Z()};
}
kernel::Vec3 ToVec(const gp_Dir& d) {
    return {d.X(), d.Y(), d.Z()};
}
bool AreParallel(const gp_Dir& a, const gp_Dir& b) {
    return a.XYZ().Crossed(b.XYZ()).Modulus() < kParallel;
}
bool ArePerpendicular(const gp_Dir& a, const gp_Dir& b) {
    return std::abs(a.Dot(b)) < kParallel;
}
double Along(const gp_Dir& direction, const gp_Pnt& p) {
    return p.XYZ().Dot(direction.XYZ());
}

ShapeMap SubShapes(const TopoDS_Shape& shape, TopAbs_ShapeEnum type) {
    ShapeMap map;
    if (!shape.IsNull()) {
        TopExp::MapShapes(shape, type, map);
    }
    return map;
}

std::vector<TopoDS_Shape> SolidsIn(const TopoDS_Shape& shape) {
    std::vector<TopoDS_Shape> out;
    const ShapeMap solids = SubShapes(shape, TopAbs_SOLID);
    for (int i = 1; i <= solids.Extent(); ++i) {
        out.push_back(solids.FindKey(i));
    }
    return out;
}

TopoDS_Shape Tidy(const TopoDS_Shape& shape) {
    return Try(TopoDS_Shape(), [&]() -> TopoDS_Shape {
        const auto solids = SolidsIn(shape);
        if (solids.size() != 1) {
            return {};
        }
        TopoDS_Solid solid = TopoDS::Solid(CopyOf(solids.front()));
        BRepLib::OrientClosedSolid(solid); // Some programs write solids inside out.
        const TopoDS_Shape unified = Try(TopoDS_Shape(), [&] { return Unified(WithPlainGeometry(solid)); });
        const auto repaired = [&] {
            ShapeFix_Shape fix(CopyOf(unified)); // Joined faces can have their borders in the wrong order.
            fix.Perform();
            return fix.Shape();
        };
        using Attempt = std::function<TopoDS_Shape()>;
        for (const Attempt& attempt : {Attempt([&] { return unified; }), Attempt(repaired), Attempt([&]() -> TopoDS_Shape { return solid; })}) {
            const TopoDS_Shape candidate = Try(TopoDS_Shape(), attempt);
            const auto found = SolidsIn(candidate);
            if (found.size() == 1 && BRepCheck_Analyzer(found.front(), true).IsValid()) {
                return found.front();
            }
        }
        return {};
    });
}

double VolumeOf(const TopoDS_Shape& shape) {
    return VolumeWithin(shape, kMassTolerance).Mass();
}
double AreaOf(const TopoDS_Shape& shape) {
    thread_local Measured<double> measured;
    return measured.For(shape, kMassTolerance, [&] { return kernel::PlainSurfaceProperties(shape, kMassTolerance).Mass(); });
}

double SizeOf(const TopoDS_Shape& shape) {
    Bnd_Box box;
    BRepBndLib::AddOptimal(shape, box, false, false);
    return box.IsVoid() ? 0.0 : std::sqrt(box.SquareExtent());
}

Extent ExtentAlong(const TopoDS_Shape& shape, const gp_Dir& direction) {
    gp_Trsf turn;
    turn.SetTransformation(gp_Ax3(gp_Pnt(0.0, 0.0, 0.0), direction)); // Into these axes
    Bnd_Box box;
    BRepBndLib::AddOptimal(BRepBuilderAPI_Transform(shape, turn, true).Shape(), box, false, false);
    if (box.IsVoid()) {
        return {};
    }
    return {box.CornerMin().Z(), box.CornerMax().Z()};
}

StopBooleans::StopBooleans(std::function<bool()> isOverNow) : isOver_(std::move(isOverNow)), before_(isOver) {
    isOver = &isOver_;
}
StopBooleans::~StopBooleans() {
    isOver = before_;
}

bool AreSame(const TopoDS_Shape& a, const TopoDS_Shape& b, double apart) {
    if (a.IsNull() || b.IsNull()) {
        return false;
    }
    return Try(false, [&] {
        const double size = SizeOf(a);
        // How far they are apart, as a multiple of what may be.
        const auto measure = [&](double tolerance) {
            const Mass first = MassOf(a, tolerance);
            const Mass second = MassOf(b, tolerance);
            const double looser = std::max(1.0, apart / (1.0e-6 * std::max(std::abs(first.volume), 1.0e-9)));
            const auto off = [](double x, double y, double allowed) {
                const double larger = std::max(std::abs(x), std::abs(y));
                return larger > 0.0 ? std::abs(x - y) / (allowed * larger) : 0.0;
            };
            return std::max({off(first.volume, second.volume, 1.0e-6), off(first.area, second.area, 1.0e-5),
                             first.center.Distance(second.center) / (1.0e-6 * size + 1.0e-7),
                             off(first.inertia[0], second.inertia[0], 1.0e-5), off(first.inertia[1], second.inertia[1], 1.0e-5),
                             off(first.inertia[2], second.inertia[2], 1.0e-5)}) /
                   looser;
        };
        // Most attempts are far off, which shows much faster.
        constexpr double kRough = 1.0e-4;
        constexpr double kFarOff = 3000.0;
        if (measure(kRough) > kFarOff) {
            return false;
        }
        const double off = measure(kMassTolerance);
        // A round face whose border is in pieces can alone be off by this much. Then a closer look decides.
        constexpr double kUnsure = 5.0;
        return off <= 1.0 || (off <= kUnsure && measure(0.01 * kMassTolerance) <= 1.0);
    });
}

double DistanceToSurface(const gp_Pnt& p, const TopoDS_Shape& shape) {
    // Inside a solid the distance would be zero, so this asks its shell.
    BRep_Builder builder;
    TopoDS_Compound shells;
    builder.MakeCompound(shells);
    const ShapeMap found = SubShapes(shape, TopAbs_SHELL);
    for (int i = 1; i <= found.Extent(); ++i) {
        builder.Add(shells, found.FindKey(i));
    }
    const BRepExtrema_DistShapeShape distance(BRepBuilderAPI_MakeVertex(p).Vertex(),
                                              found.IsEmpty() ? shape : TopoDS_Shape(shells));
    return distance.IsDone() ? distance.Value() : 0.0;
}

SurfaceDistance::SurfaceDistance(const TopoDS_Shape& shape) {
    const ShapeMap found = SubShapes(shape, TopAbs_FACE);
    for (int i = 1; i <= found.Extent(); ++i) {
        Bnd_Box box;
        BRepBndLib::Add(found.FindKey(i), box, false);
        if (!box.IsVoid()) {
            faces_.push_back({found.FindKey(i), box.CornerMin(), box.CornerMax()});
        }
    }
    // Where several boxes hold a point, small faces are asked first: they are quicker, and one that holds it ends the search.
    std::sort(faces_.begin(), faces_.end(), [](const Boxed& a, const Boxed& b) {
        return a.low.SquareDistance(a.high) < b.low.SquareDistance(b.high);
    });
}

namespace {

/// The parameters of the nearest place on a freely formed surface, searched from the nearest of many points on it.
std::optional<gp_Pnt2d> NearestOnFreeForm(const gp_Pnt& p, const BRepAdaptor_Surface& surface, const gp_Pnt2d& low, const gp_Pnt2d& high) {
    constexpr int kAlong = 300;
    constexpr int kAcross = 6;
    gp_Pnt2d best;
    double least = -1.0;
    for (const auto& [countU, countV] : {std::pair(kAlong, kAcross), std::pair(kAcross, kAlong)}) {
        for (int i = 0; i <= countU; ++i) {
            for (int j = 0; j <= countV; ++j) {
                const gp_Pnt2d at(low.X() + (high.X() - low.X()) * i / countU, low.Y() + (high.Y() - low.Y()) * j / countV);
                const double here = surface.Value(at.X(), at.Y()).SquareDistance(p);
                if (least < 0.0 || here < least) {
                    least = here;
                    best = at;
                }
            }
        }
    }
    Extrema_GenLocateExtPS near(surface);
    near.Perform(p, best.X(), best.Y());
    if (!near.IsDone()) {
        return std::nullopt;
    }
    double u = 0.0;
    double v = 0.0;
    near.Point().Parameter(u, v);
    return gp_Pnt2d(u, v);
}

/// The distance to the inside of a face. None when the nearest place of its surface lies outside the face. Open CASCADE
/// misses that place on the strips of a thread, which wind around many times.
std::optional<double> DistanceInside(const gp_Pnt& p, const TopoDS_Face& face) {
    const BRepAdaptor_Surface surface(face, false);
    double u0 = 0.0;
    double u1 = 0.0;
    double v0 = 0.0;
    double v1 = 0.0;
    BRepTools::UVBounds(face, u0, u1, v0, v1);
    double u = 0.0;
    double v = 0.0;
    switch (surface.GetType()) {
    case GeomAbs_Plane:
        ElSLib::Parameters(surface.Plane(), p, u, v);
        break;
    case GeomAbs_Cylinder:
        ElSLib::Parameters(surface.Cylinder(), p, u, v);
        break;
    case GeomAbs_Cone:
        ElSLib::Parameters(surface.Cone(), p, u, v);
        break;
    default:
        if (const auto near = NearestOnFreeForm(p, surface, gp_Pnt2d(u0, v0), gp_Pnt2d(u1, v1))) {
            near->Coord(u, v);
        } else {
            return std::nullopt;
        }
    }
    // A strip that winds around a cylinder meets the same place of the surface again in every turn
    const double turn = surface.IsUPeriodic() ? surface.UPeriod() : 0.0;
    const double first = turn > 0.0 ? u - turn * std::floor((u - u0) / turn) : u; // The first one after u0
    const BRepTopAdaptor_FClass2d inside(face, 1.0e-7);
    for (double at = first; at <= std::max(u1, first) + Precision::PConfusion(); at += turn) {
        if (inside.Perform(gp_Pnt2d(at, v), false) != TopAbs_OUT) {
            return surface.Value(at, v).Distance(p);
        }
        if (turn <= 0.0) {
            break;
        }
    }
    return std::nullopt;
}

} // namespace

double SurfaceDistance::From(const gp_Pnt& p) const {
    std::vector<std::pair<double, const TopoDS_Shape*>> order; // By the least that the distance can be
    for (const auto& [face, low, high] : faces_) {
        double square = 0.0;
        for (int axis = 1; axis <= 3; ++axis) {
            const double off = std::max({low.Coord(axis) - p.Coord(axis), p.Coord(axis) - high.Coord(axis), 0.0});
            square += off * off;
        }
        order.emplace_back(std::sqrt(square), &face);
    }
    std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    const TopoDS_Shape point = BRepBuilderAPI_MakeVertex(p).Vertex();
    double closest = -1.0;
    for (const auto& [least, face] : order) {
        if (closest >= 0.0 && least >= closest - Precision::Confusion()) {
            break;
        }
        const BRepExtrema_DistShapeShape distance(point, *face);
        if (distance.IsDone() && (closest < 0.0 || distance.Value() < closest)) {
            closest = distance.Value();
        }
        if (distance.IsDone() && distance.Value() > 1.0e-3) {
            const auto again = Try(std::optional<double>(), [&] { return DistanceInside(p, TopoDS::Face(*face)); });
            closest = again ? std::min(closest, *again) : closest;
        }
    }
    return std::max(closest, 0.0);
}

gp_Pnt PointOn(const TopoDS_Edge& edge, double fraction) {
    const BRepAdaptor_Curve curve(edge);
    return curve.Value(curve.FirstParameter() + fraction * (curve.LastParameter() - curve.FirstParameter()));
}

TopoDS_Shape Fuse(const TopoDS_Shape& a, const TopoDS_Shape& b) {
    return RunBoolean<BRepAlgoAPI_Fuse>(a, b);
}
TopoDS_Shape Cut(const TopoDS_Shape& a, const TopoDS_Shape& b) {
    return RunBoolean<BRepAlgoAPI_Cut>(a, b);
}
TopoDS_Shape Common(const TopoDS_Shape& a, const TopoDS_Shape& b) {
    return RunBoolean<BRepAlgoAPI_Common>(a, b);
}
TopoDS_Shape WithoutFaces(const TopoDS_Shape& part, const std::vector<int>& faces) {
    return Try(TopoDS_Shape(), [&]() -> TopoDS_Shape {
        const ShapeMap all = SubShapes(part, TopAbs_FACE);
        BRepAlgoAPI_Defeaturing healing;
        healing.SetShape(part);
        for (const int face : faces) {
            healing.AddFaceToRemove(all.FindKey(face + 1));
        }
        healing.SetRunParallel(true);
        if (!BuildInTime(healing) || !healing.IsDone() || healing.HasErrors()) {
            return {};
        }
        return Tidy(healing.Shape());
    });
}
TopoDS_Shape Extruded(const TopoDS_Shape& faces, const gp_Dir& direction, double length) {
    return Try(TopoDS_Shape(), [&]() -> TopoDS_Shape {
        return BRepPrimAPI_MakePrism(faces, gp_Vec(direction) * length, true).Shape();
    });
}

TopoDS_Shape SectionOf(const TopoDS_Shape& solid, const gp_Pnt& at, const gp_Dir& normal) {
    return Try(TopoDS_Shape(), [&]() -> TopoDS_Shape {
        Bnd_Box box;
        BRepBndLib::Add(solid, box);
        double x0 = 0.0;
        double y0 = 0.0;
        double z0 = 0.0;
        double x1 = 0.0;
        double y1 = 0.0;
        double z1 = 0.0;
        box.Get(x0, y0, z0, x1, y1, z1);
        const gp_Pnt center(0.5 * (x0 + x1), 0.5 * (y0 + y1), 0.5 * (z0 + z1));
        const gp_Pnt middle = center.Translated(gp_Vec(normal) * (Along(normal, at) - Along(normal, center)));
        const double reach = center.Distance(gp_Pnt(x1, y1, z1)) * 1.1 + 1.0;
        const TopoDS_Face sheet =
            BRepBuilderAPI_MakeFace(gp_Pln(middle, normal), -reach, reach, -reach, reach).Face();
        return SectionWith(solid, sheet);
    });
}

TopoDS_Shape SectionWith(const TopoDS_Shape& solid, const TopoDS_Face& sheet) {
    return Try(TopoDS_Shape(), [&]() -> TopoDS_Shape {
        const TopoDS_Shape found = RunBoolean<BRepAlgoAPI_Common>(sheet, solid);
        return found.IsNull() || SubShapes(found, TopAbs_FACE).IsEmpty() ? TopoDS_Shape() : Unified(found);
    });
}

TopoDS_Shape MakeGroup(const std::vector<TopoDS_Shape>& shapes) {
    if (shapes.size() == 1) {
        return shapes.front();
    }
    BRep_Builder builder;
    TopoDS_Compound group;
    builder.MakeCompound(group);
    for (const auto& shape : shapes) {
        builder.Add(group, shape);
    }
    return group;
}

} // namespace spark3d::recognition
