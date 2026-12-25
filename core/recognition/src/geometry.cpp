#include "geometry.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepGProp.hxx>
#include <BRepLib.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRep_Builder.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <GProp_PrincipalProps.hxx>
#include <Message_ProgressIndicator.hxx>
#include <Message_ProgressScope.hxx>
#include <NCollection_List.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <TopExp.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Solid.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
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

class UntilOver : public Message_ProgressIndicator {
protected:
    bool UserBreak() override { return isOver != nullptr && (*isOver)(); }
    void Show(const Message_ProgressScope& /*scope*/, const bool /*isForced*/) override {}
};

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
        if (isOver == nullptr) {
            algorithm.Build();
        } else {
            const occ::handle<UntilOver> progress = new UntilOver;
            algorithm.Build(progress->Start());
            if ((*isOver)()) {
                return {};
            }
        }
        return algorithm.IsDone() ? algorithm.Shape() : TopoDS_Shape();
    });
}

// Without a tolerance, Open CASCADE is off by up to one in a thousand on faces with spline edges.
constexpr double kMassTolerance = 1.0e-7;

struct Mass {
    double volume = 0.0;
    double area = 0.0;
    gp_Pnt center;
    double inertia[3] = {0.0, 0.0, 0.0};
};
Mass MassOf(const TopoDS_Shape& shape) {
    GProp_GProps volume;
    BRepGProp::VolumeProperties(shape, volume, kMassTolerance);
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
        for (const TopoDS_Shape& candidate : {Try(TopoDS_Shape(), [&] { return Unified(WithPlainGeometry(solid)); }), TopoDS_Shape(solid)}) {
            const auto found = SolidsIn(candidate);
            if (found.size() == 1 && BRepCheck_Analyzer(found.front(), true).IsValid()) {
                return found.front();
            }
        }
        return {};
    });
}

double VolumeOf(const TopoDS_Shape& shape) {
    GProp_GProps props;
    BRepGProp::VolumeProperties(shape, props, kMassTolerance);
    return props.Mass();
}
double AreaOf(const TopoDS_Shape& shape) {
    GProp_GProps props;
    BRepGProp::SurfaceProperties(shape, props, kMassTolerance);
    return props.Mass();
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
        const Mass first = MassOf(a);
        const Mass second = MassOf(b);
        const double looser = std::max(1.0, apart / (1.0e-6 * std::max(std::abs(first.volume), 1.0e-9)));
        const auto near = [looser](double x, double y, double tolerance) {
            return std::abs(x - y) <= looser * tolerance * std::max(std::abs(x), std::abs(y));
        };
        const double size = SizeOf(a);
        return near(first.volume, second.volume, 1.0e-6) && near(first.area, second.area, 1.0e-5) &&
               first.center.Distance(second.center) <= looser * (1.0e-6 * size + 1.0e-7) &&
               near(first.inertia[0], second.inertia[0], 1.0e-5) &&
               near(first.inertia[1], second.inertia[1], 1.0e-5) &&
               near(first.inertia[2], second.inertia[2], 1.0e-5);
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
