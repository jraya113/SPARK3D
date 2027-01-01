#include "spark3d/kernel/plastic_features.hpp"

#include "solid_helpers.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/kernel/sketch_profile.hpp"
#include "spark3d/kernel/solid_features.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepGProp.hxx>
#include <BRepOffsetAPI_MakeOffset.hxx>
#include <BRepPrimAPI_MakeCone.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepTools.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <GeomAbs_JoinType.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax2.hxx>
#include <gp_Pln.hxx>
#include <gp_Trsf.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <numbers>
#include <optional>
#include <set>
#include <utility>

namespace spark3d::kernel {

namespace {

using Out = Result<Shape>;
using Change = Result<BodyChange>;
constexpr double kRadians = std::numbers::pi / 180.0;
constexpr double kLeastVolume = 1.0e-6;

/// A place with its own directions. `along` points into the body that a feature stands on.
struct Frame {
    gp_Pnt origin;
    gp_Dir along;
    gp_Dir side;

    [[nodiscard]] gp_Dir Across() const { return side.Crossed(along); }
    [[nodiscard]] gp_Pnt At(double onSide, double onAlong, double onAcross = 0.0) const {
        return origin.Translated(gp_Vec(side) * onSide + gp_Vec(along) * onAlong + gp_Vec(Across()) * onAcross);
    }
};

Vec3 Times(const gp_Dir& direction, double length) {
    return {direction.X() * length, direction.Y() * length, direction.Z() * length};
}

/// A plate of `width`, with its middle in the plane of `along` and `side`. The corners are (side, along).
Out Plate(const Frame& frame, const std::vector<std::pair<double, double>>& corners, double width) {
    BRepBuilderAPI_MakePolygon outline;
    for (const auto& [side, along] : corners) {
        outline.Add(frame.At(side, along, -0.5 * width));
    }
    outline.Close();
    const BRepBuilderAPI_MakeFace face(outline.Wire(), true);
    if (!face.IsDone()) {
        return Out::Failure("The sizes do not make a closed outline");
    }
    TopoDS_Shape plate = BRepPrimAPI_MakePrism(face.Face(), gp_Vec(frame.Across()) * width).Shape();
    OrientSolid(plate);
    return Out::Success(WrapShape(plate));
}

/// A flat rectangle at a right angle to `along`, from `low` to `high` on the side.
Shape Pad(const Frame& frame, double low, double high, double width, double at) {
    BRepBuilderAPI_MakePolygon outline;
    outline.Add(frame.At(low, at, -0.5 * width));
    outline.Add(frame.At(high, at, -0.5 * width));
    outline.Add(frame.At(high, at, 0.5 * width));
    outline.Add(frame.At(low, at, 0.5 * width));
    outline.Close();
    return WrapShape(BRepBuilderAPI_MakeFace(outline.Wire(), true).Face());
}

TopoDS_Shape Rod(const Frame& frame, double diameter, double from, double to) {
    return BRepPrimAPI_MakeCylinder(gp_Ax2(frame.At(0.0, from), frame.along), 0.5 * diameter, to - from).Shape();
}

/// Joins what several places give. Fails with the first error.
class Pieces {
public:
    void Add(const Out& piece) {
        if (!piece && error_.empty()) {
            error_ = piece.error;
        } else if (piece) {
            all_.push_back(piece.value);
        }
    }
    void Add(const TopoDS_Shape& piece) { all_.push_back(WrapShape(piece)); }
    [[nodiscard]] const std::string& Error() const { return error_; }
    [[nodiscard]] Out United() const {
        return !error_.empty() ? Out::Failure(error_) : all_.empty() ? Out::Success({}) : UniteSolids(all_);
    }

private:
    std::vector<Shape> all_;
    std::string error_;
};

Change Changed(const Pieces& add, const Pieces& cut, double fillet) {
    const auto added = add.United();
    const auto removed = cut.United();
    if (!added || !removed) {
        return Change::Failure(added ? removed.error : added.error);
    }
    return Change::Success({added.value, removed.value, fillet});
}

double VolumeOf(const Shape& shape) {
    const auto volume = KernelAdapter::ComputeVolume(shape);
    return volume ? volume.value : 0.0;
}

int SolidsOf(const Shape& shape) {
    return SubShapes(UnwrapShape(shape), TopAbs_SOLID).Extent();
}

bool LiesIn(const Plane3& plane, const TopoDS_Edge& edge) {
    const gp_Pln flat(ToPoint(plane.origin), ToDirection(plane.normal));
    const BRepAdaptor_Curve curve(edge);
    const double first = curve.FirstParameter();
    const double last = curve.LastParameter();
    return std::ranges::all_of(std::array{0.0, 0.3, 0.6, 1.0},
                               [&](double t) { return flat.Distance(curve.Value(first + t * (last - first))) < 1.0e-5; });
}

/// The edges where faces of the body before meet new ones, without those in the parting plane.
std::vector<int> CornersOf(const TopoDS_Shape& joined, const TopologyHistory& history, const std::optional<Plane3>& parting) {
    std::set<int> old;
    for (const auto& faces : history.faces) {
        old.insert(faces.begin(), faces.end());
    }
    const ShapeMap faces = SubShapes(joined, TopAbs_FACE);
    const ShapeMap edges = SubShapes(joined, TopAbs_EDGE);
    std::vector<std::pair<bool, bool>> beside(static_cast<std::size_t>(edges.Extent()));
    for (int i = 1; i <= faces.Extent(); ++i) {
        const ShapeMap around = SubShapes(faces.FindKey(i), TopAbs_EDGE);
        for (int k = 1; k <= around.Extent(); ++k) {
            auto& [isOld, isNew] = beside[static_cast<std::size_t>(edges.FindIndex(around.FindKey(k)) - 1)];
            (old.contains(i - 1) ? isOld : isNew) = true;
        }
    }
    std::vector<int> corners;
    for (std::size_t i = 0; i < beside.size(); ++i) {
        if (beside[i].first && beside[i].second &&
            !(parting && LiesIn(*parting, TopoDS::Edge(edges.FindKey(static_cast<int>(i) + 1))))) {
            corners.push_back(static_cast<int>(i));
        }
    }
    return corners;
}

Frame FrameOf(const Axis3& axis, double turnDegrees) {
    const gp_Ax2 any(ToPoint(axis.origin), ToDirection(axis.direction));
    return {any.Location(), any.Direction(), any.XDirection().Rotated(any.Axis(), turnDegrees * kRadians)};
}

/// `along` points back to the body that the arm stands on.
Frame FrameOf(const SnapSpec::Place& place) {
    return {ToPoint(place.at), ToDirection(place.insertion).Reversed(), ToDirection(place.side)};
}

const char* CheckSnap(const SnapSpec& spec) {
    if (spec.places.empty()) {
        return "Choose at least one place";
    }
    if (std::min({spec.width, spec.thickness, spec.reach, spec.catchDepth}) <= 0.0 || spec.landing < 0.0 ||
        spec.clearance < 0.0 || spec.fillet < 0.0) {
        return "The sizes of a snap fit must be larger than zero";
    }
    if (spec.entryDegrees < 5.0 || spec.entryDegrees > 80.0 || spec.retentionDegrees < 20.0 || spec.retentionDegrees > 90.0) {
        return "The entry angle must be between 5 and 80 degrees, and the holding angle between 20 and 90";
    }
    return nullptr;
}

/// How much the slopes in front of and behind the top of a hook add to its length.
struct Slopes {
    double entry;
    double retention;
};
Slopes SlopesOf(const SnapSpec& spec) {
    return {spec.catchDepth / std::tan(spec.entryDegrees * kRadians),
            spec.retentionDegrees >= 90.0 ? 0.0 : spec.catchDepth / std::tan(spec.retentionDegrees * kRadians)};
}

/// The edges of the longest opening of a face, or of its outside.
std::vector<int> LoopOf(const Shape& body, int face, bool outside) {
    const ShapeMap faces = SubShapes(UnwrapShape(body), TopAbs_FACE);
    if (face >= faces.Extent()) {
        return {};
    }
    const ShapeMap edges = SubShapes(UnwrapShape(body), TopAbs_EDGE);
    const ShapeMap loops = SubShapes(faces.FindKey(face + 1), TopAbs_WIRE);
    const TopoDS_Wire outer = BRepTools::OuterWire(TopoDS::Face(faces.FindKey(face + 1)));
    double longest = 0.0;
    std::vector<int> found;
    for (int i = 1; i <= loops.Extent(); ++i) {
        if (loops.FindKey(i).IsSame(outer) != outside) {
            continue;
        }
        GProp_GProps lengths;
        BRepGProp::LinearProperties(loops.FindKey(i), lengths);
        if (lengths.Mass() <= longest) {
            continue;
        }
        longest = lengths.Mass();
        found.clear();
        const ShapeMap around = SubShapes(loops.FindKey(i), TopAbs_EDGE);
        for (int k = 1; k <= around.Extent(); ++k) {
            found.push_back(edges.FindIndex(around.FindKey(k)) - 1);
        }
    }
    return found;
}

/// Adds the part of an arm between the parting plane and its body. There is none if the plane lies on the body.
void AddRoot(Pieces& add, const Frame& frame, const SnapSpec& spec, const Shape& body) {
    const Shape foot = Pad(frame, -spec.thickness, 0.0, spec.width, 0.0);
    if (const auto root = ExtrudeToNext(foot, Times(frame.along, 1.0), body, false)) {
        add.Add(root);
        return;
    }
    constexpr double kSkin = 0.01;
    const auto skin = KernelAdapter::Extrude(foot, Times(frame.along, 1.0), kSkin);
    const auto inside = skin ? KernelAdapter::Boolean(skin.value, body, BooleanOp::Common) : skin;
    if (!inside || VolumeOf(inside.value) < 0.99 * spec.thickness * spec.width * kSkin) {
        add.Add(Out::Failure("The arm does not reach its body. Move the point, or choose the other side"));
    }
}

} // namespace

Result<Shape> ApplyChange(const Shape& body, const BodyChange& change, TopologyHistory* history) {
    return Guarded("The body could not be changed", [&]() -> Out {
        const int solids = SolidsOf(body);
        Shape made = body;
        TopologyHistory total;
        bool isFirst = true;
        const auto follow = [&](const TopologyHistory& step) {
            total = isFirst ? step : JoinHistories(total, step);
            isFirst = false;
        };
        if (change.add.Impl()) {
            TopologyHistory step;
            const auto joined = KernelAdapter::Boolean(made, change.add, BooleanOp::Fuse, &step);
            if (!joined) {
                return joined;
            }
            if (SolidsOf(joined.value) > solids) {
                return Out::Failure("The new shape does not touch the body");
            }
            made = joined.value;
            follow(step);
            if (change.fillet > 0.0) {
                TopologyHistory rounding;
                const auto corners = CornersOf(UnwrapShape(made), step, change.parting);
                auto rounded = corners.empty() ? Out::Success(made)
                                               : KernelAdapter::FilletEdges(made, corners, change.fillet, &rounding);
                if (!rounded) {
                    // Some corners have no room, such as those of an arm close to a wall. They stay sharp.
                    // Halves of the list that fit go in at once, which saves most of the attempts.
                    std::vector<int> fitting;
                    const std::function<void(std::size_t, std::size_t)> addFitting = [&](std::size_t from, std::size_t to) {
                        const std::size_t before = fitting.size();
                        for (std::size_t i = from; i < to; ++i) {
                            fitting.push_back(corners[i]);
                        }
                        TopologyHistory attempt;
                        if (const auto more = KernelAdapter::FilletEdges(made, fitting, change.fillet, &attempt)) {
                            rounded = more;
                            rounding = attempt;
                            return;
                        }
                        fitting.resize(before);
                        if (to - from > 1) {
                            const std::size_t middle = (from + to) / 2;
                            addFitting(from, middle);
                            addFitting(middle, to);
                        }
                    };
                    if (corners.size() > 1) {
                        addFitting(0, corners.size() / 2);
                        addFitting(corners.size() / 2, corners.size());
                    }
                }
                if (!rounded) {
                    return Out::Failure("The radius at the wall does not fit. Make it smaller, or 0");
                }
                made = rounded.value;
                if (!corners.empty()) {
                    follow(rounding);
                }
            }
        }
        if (change.cut.Impl()) {
            TopologyHistory step;
            const auto cut = KernelAdapter::Boolean(made, change.cut, BooleanOp::Cut, &step);
            if (!cut) {
                return cut;
            }
            if (!change.add.Impl() && VolumeOf(cut.value) > VolumeOf(made) - kLeastVolume) {
                return Out::Failure("The new shape does not touch the body");
            }
            if (SolidsOf(cut.value) != solids) {
                return Out::Failure("These sizes would cut the body into pieces");
            }
            made = cut.value;
            follow(step);
        }
        if (isFirst) {
            return Out::Failure("Nothing would change");
        }
        if (history) {
            *history = std::move(total);
        }
        return Out::Success(made);
    });
}

Change MakeBosses(const Shape& body, const BossSpec& spec) {
    return Guarded("The bosses could not be built", [&]() -> Change {
        if (spec.axes.empty()) {
            return Change::Failure("Choose at least one place");
        }
        if (spec.hole <= 0.0 || spec.diameter <= spec.hole) {
            return Change::Failure("The boss must be wider than its hole");
        }
        if (spec.draftDegrees < 0.0 || spec.draftDegrees > 30.0) {
            return Change::Failure("The draft angle must be between 0 and 30 degrees");
        }
        if (spec.collar != 0.0 && (spec.collarDiameter <= spec.hole || spec.collarDiameter >= spec.diameter)) {
            return Change::Failure("There is no room for the centering collar between the hole and the outside of the boss");
        }
        if (spec.seat != ScrewSeat::None && (spec.seatDiameter <= spec.hole || spec.seatDistance <= 0.0)) {
            return Change::Failure("The screw head must be wider than the hole");
        }
        const double coneHeight = 0.5 * (spec.seatDiameter - spec.hole);
        if (spec.seat == ScrewSeat::Countersunk && coneHeight >= spec.seatDistance) {
            return Change::Failure("The countersink is deeper than the material under the screw head");
        }
        const auto& ribs = spec.ribs;
        if (ribs.count < 0 || ribs.count > 12 ||
            (ribs.count > 0 && (ribs.thickness <= 0.0 || ribs.thickness >= spec.diameter || ribs.length <= 0.0 || ribs.start < 0.0))) {
            return Change::Failure("The ribs need a thickness and a length, and there can be up to 12");
        }
        Pieces add;
        Pieces cut;
        for (const auto& axis : spec.axes) {
            const Frame frame = FrameOf(axis, ribs.turnDegrees);
            const Vec3 along = Times(frame.along, 1.0);
            const double far = ReachAlong(body, axis.origin, along) + 1.0;
            ProfileCurve circle{SketchCurveKind::Circle, {{0.0, 0.0}}, 0.5 * spec.diameter};
            const auto outline = MakeProfileFaces({circle}, {axis.origin, along, Times(frame.side, 1.0)});
            const auto post = outline ? ExtrudeToNext(outline.value, along, body, false, -spec.draftDegrees) : outline;
            if (!post) {
                return Change::Failure("A boss does not reach the body. Move its point, or choose the other side");
            }
            add.Add(post);
            for (int i = 0; i < ribs.count; ++i) {
                Frame rib = frame;
                rib.side = frame.side.Rotated(gp_Ax1(frame.origin, frame.along), 2.0 * std::numbers::pi * i / ribs.count);
                const double wall = 0.5 * spec.diameter;
                const double end = wall + ribs.length;
                const auto plate = ExtrudeToNext(Pad(rib, 0.0, end, ribs.thickness, ribs.start), along, body, false);
                if (!plate) {
                    return Change::Failure("A rib of a boss does not reach the body. Make the ribs shorter or turn them");
                }
                const auto corner = Plate(rib, {{wall, ribs.start}, {end + 1.0, ribs.start}, {end + 1.0, ribs.start + ribs.length + 1.0}},
                                          2.0 * ribs.thickness);
                add.Add(corner ? KernelAdapter::Boolean(plate.value, corner.value, BooleanOp::Cut) : corner);
            }
            if (spec.collar > 0.0) {
                add.Add(Rod(frame, spec.collarDiameter, -spec.collar, 0.5 * spec.hole));
            } else if (spec.collar < 0.0) {
                cut.Add(Rod(frame, spec.collarDiameter, -1.0, -spec.collar));
            }
            const double start = -std::max(spec.collar, 0.0) - 1.0;
            cut.Add(Rod(frame, spec.hole, start, spec.holeDepth > 0.0 ? spec.holeDepth : far));
            if (spec.seat != ScrewSeat::None) {
                if (spec.seatDistance >= far - 1.0) {
                    return Change::Failure("The screw head would lie outside the body. Use less material under it");
                }
                cut.Add(Rod(frame, spec.seatDiameter, spec.seatDistance, far));
            }
            if (spec.seat == ScrewSeat::Countersunk) {
                cut.Add(BRepPrimAPI_MakeCone(gp_Ax2(frame.At(0.0, spec.seatDistance - coneHeight), frame.along),
                                             0.5 * spec.hole, 0.5 * spec.seatDiameter, coneHeight).Shape());
            }
        }
        return Changed(add, cut, spec.fillet);
    });
}

Change MakeSnapHooks(const Shape& body, const SnapSpec& spec) {
    return Guarded("The hooks could not be built", [&]() -> Change {
        if (const char* wrong = CheckSnap(spec)) {
            return Change::Failure(wrong);
        }
        const auto [entry, retention] = SlopesOf(spec);
        Pieces add;
        for (const auto& place : spec.places) {
            const Frame frame = FrameOf(place);
            AddRoot(add, frame, spec, body);
            const double top = spec.reach + retention + spec.landing;
            add.Add(Plate(frame, {{-spec.thickness, 0.0}, {0.0, 0.0}, {0.0, -spec.reach},
                                  {spec.catchDepth, -spec.reach - retention}, {spec.catchDepth, -top - 1.0e-3},
                                  {0.0, -top - entry}, {-spec.thickness, -top - entry}}, spec.width));
        }
        return Changed(add, {}, spec.fillet);
    });
}

Change MakeSnapGrooves(const SnapSpec& spec) {
    return Guarded("The grooves could not be built", [&]() -> Change {
        if (const char* wrong = CheckSnap(spec)) {
            return Change::Failure(wrong);
        }
        const auto [entry, retention] = SlopesOf(spec);
        const double gap = spec.clearance;
        Pieces cut;
        for (const auto& place : spec.places) {
            const Frame frame = FrameOf(place);
            const double end = -(spec.reach + retention + spec.landing + entry + gap);
            // The room for the arm starts a little before the parting plane, so that no skin stays there.
            cut.Add(Plate(frame, {{-spec.thickness - gap, 0.01}, {gap, 0.01}, {gap, -spec.reach},
                                  {spec.catchDepth + gap, -spec.reach - retention}, {spec.catchDepth + gap, end},
                                  {-spec.thickness - gap, end}}, spec.width + 2.0 * gap));
        }
        return Changed({}, cut, 0.0);
    });
}

Change MakeSnapLoops(const Shape& body, const SnapSpec& spec) {
    return Guarded("The loops could not be built", [&]() -> Change {
        if (const char* wrong = CheckSnap(spec)) {
            return Change::Failure(wrong);
        }
        const auto [entry, retention] = SlopesOf(spec);
        const double frameWidth = spec.thickness; // Of the material around the window
        const double window = spec.width - 2.0 * frameWidth;
        if (window <= 2.0 * spec.clearance) {
            return Change::Failure("The arm is too narrow for a window. Make it wider or thinner");
        }
        const double height = retention + spec.landing + entry;
        if (height + 2.0 * spec.clearance >= spec.reach) {
            return Change::Failure("The window is longer than the arm. Make the reach longer or the hook smaller");
        }
        Pieces add;
        Pieces cut;
        for (const auto& place : spec.places) {
            const Frame frame = FrameOf(place);
            AddRoot(add, frame, spec, body);
            const double end = -spec.reach - frameWidth;
            add.Add(Plate(frame, {{-spec.thickness, 0.0}, {0.0, 0.0}, {0.0, end}, {-spec.thickness, end}}, spec.width));
            const double low = -spec.reach + height + 2.0 * spec.clearance;
            cut.Add(Plate(frame, {{-spec.thickness - 1.0, low}, {1.0, low}, {1.0, -spec.reach}, {-spec.thickness - 1.0, -spec.reach}},
                          window));
        }
        return Changed(add, cut, spec.fillet);
    });
}

Change MakeSnapWedges(const Shape& body, const SnapSpec& spec) {
    return Guarded("The wedges could not be built", [&]() -> Change {
        if (const char* wrong = CheckSnap(spec)) {
            return Change::Failure(wrong);
        }
        const auto [entry, retention] = SlopesOf(spec);
        const double gap = spec.clearance;
        const double width = spec.width - 2.0 * (spec.thickness + gap);
        if (width <= 0.0) {
            return Change::Failure("The arm is too narrow for a window. Make it wider or thinner");
        }
        Pieces add;
        for (const auto& place : spec.places) {
            const Frame frame = FrameOf(place);
            // The loop comes from the parting plane, so the slope is on that side.
            const double holds = -spec.reach + gap;
            const double begins = holds + retention + spec.landing + entry;
            add.Add(Plate(frame, {{0.0, holds}, {0.0, begins}, {-spec.catchDepth, begins - entry},
                                  {-spec.catchDepth, holds + retention}}, width));
            // Its foot goes to the wall, however far away that is.
            Frame foot{frame.At(0.0, 0.5 * (holds + begins)), frame.side, frame.along};
            const double half = 0.5 * (begins - holds);
            const auto base = ExtrudeToNext(Pad(foot, -half, half, width, 0.0), Times(frame.side, 1.0), body, false);
            // No foot is needed where the arm slides along the wall.
            const auto onWall = KernelAdapter::Boolean(
                body, WrapShape(BRepPrimAPI_MakePrism(UnwrapShape(Pad(foot, -half, half, width, 0.0)), gp_Vec(frame.side) * 0.01).Shape()),
                BooleanOp::Common);
            if (base) {
                add.Add(base);
            } else if (!onWall || VolumeOf(onWall.value) < kLeastVolume) {
                return Change::Failure("There is no wall for the hook. Turn the arm so that its hook side faces the wall");
            }
        }
        return Changed(add, {}, 0.0);
    });
}

namespace {

/// Makes a lip and a groove along an edge
class LipMaking {
public:
    LipMaking(const Shape& body, const LipSpec& given) : body_(body), given_(given) {}

    Result<LipShapes> Run();

private:
    using Lip = Result<LipShapes>;

    std::string FindRim();
    Out Band(double width);

    const Shape& body_;
    const LipSpec& given_;
    LipSpec spec_;
    TopoDS_Wire line_;
    ShapeMap edges_;
    TopoDS_Face rim_;
    gp_Pln plane_;
    gp_Dir out_;
};

Result<LipShapes> LipMaking::Run() {
    {
        spec_ = given_;
        if (spec_.edges.empty() && spec_.rim >= 0) {
            spec_.edges = LoopOf(body_, spec_.rim, spec_.outside);
            if (spec_.edges.empty()) {
                return Lip::Failure("The rim has no opening. Select its edges, or use its outside");
            }
        }
        if (spec_.width <= 0.0 || spec_.height <= 0.0 || spec_.clearance < 0.0) {
            return Lip::Failure("The width and the height of the lip must be larger than zero");
        }
        if (spec_.draftDegrees < 0.0 || std::tan(spec_.draftDegrees * kRadians) * spec_.height * 2.0 >= spec_.width) {
            return Lip::Failure("The draft angle leaves nothing of the top of the lip");
        }
        const auto path = MakePathFromEdges(body_, spec_.edges);
        if (!path) {
            return Lip::Failure(spec_.edges.empty() ? "Select the edges of the rim" : "The edges must form one chain without branches");
        }
        line_ = TopoDS::Wire(UnwrapShape(path.value));

        if (const std::string problem = FindRim(); !problem.empty()) {
            return Lip::Failure(problem);
        }

        const auto narrow = Band(spec_.width);
        const auto wide = spec_.clearance > 0.0 ? Band(spec_.width + spec_.clearance) : narrow;
        if (!narrow || !wide) {
            return Lip::Failure(narrow ? wide.error : narrow.error);
        }
        const double deep = spec_.height + spec_.clearance;
        LipShapes shapes;
        const auto lip = ExtrudeTapered(narrow.value, Times(out_, spec_.height), spec_.draftDegrees);
        const auto groove = ExtrudeTapered(wide.value, Times(out_, deep), spec_.draftDegrees);
        const auto own = ExtrudeTapered(wide.value, Times(out_, -deep), spec_.draftDegrees);
        for (const auto* one : {&lip, &groove, &own}) {
            if (!*one) {
                return Lip::Failure("The lip could not be built with these sizes");
            }
        }
        return Lip::Success({lip.value, groove.value, own.value});
    }
}

std::string LipMaking::FindRim() {
    // The rim is the flat face that the edges share. A single straight edge can have two of them.
    const ShapeMap faces = SubShapes(UnwrapShape(body_), TopAbs_FACE);
    edges_ = SubShapes(UnwrapShape(body_), TopAbs_EDGE);
    std::vector<TopoDS_Face> found;
    for (int i = 1; i <= faces.Extent(); ++i) {
        const ShapeMap around = SubShapes(faces.FindKey(i), TopAbs_EDGE);
        const bool hasAll = std::all_of(spec_.edges.begin(), spec_.edges.end(), [&](int edge) {
            return edge >= 0 && edge < edges_.Extent() && around.Contains(edges_.FindKey(edge + 1));
        });
        if (hasAll && PlaneOf(faces.FindKey(i)) && (spec_.rim < 0 || spec_.rim == i - 1)) {
            found.push_back(TopoDS::Face(faces.FindKey(i)));
        }
    }
    if (found.empty()) {
        return "The edges must all lie on one flat rim";
    }
    if (found.size() > 1) {
        return "These edges lie on two flat faces. Select the rim too";
    }
    rim_ = found.front();
    plane_ = *PlaneOf(rim_);
    out_ = rim_.Orientation() == TopAbs_REVERSED ? plane_.Axis().Direction().Reversed() : plane_.Axis().Direction();
    return {};
}

Out LipMaking::Band(double width) {
    const char* failure = "The lip is too wide for the rim or its corners";
    if (!BRep_Tool::IsClosed(line_)) {
        const auto isInside = [&](const Shape& strip) {
            const auto common = KernelAdapter::Boolean(
                body_, WrapShape(BRepPrimAPI_MakePrism(UnwrapShape(strip), gp_Vec(out_) * -0.05).Shape()), BooleanOp::Common);
            return common ? VolumeOf(common.value) : 0.0;
        };
        const auto left = BandAlong(line_, plane_, width, 0.0, failure);
        const auto right = BandAlong(line_, plane_, 0.0, width, failure);
        if (!left || !right) {
            return left ? left : right;
        }
        return isInside(left.value) > isInside(right.value) ? left : right;
    }
    // The rim lies inside its outer loop, and outside its other ones.
    const TopoDS_Wire outer = BRepTools::OuterWire(rim_);
    const bool isOuter = SubShapes(outer, TopAbs_EDGE).Contains(edges_.FindKey(spec_.edges.front() + 1));
    BRepOffsetAPI_MakeOffset offset(line_, GeomAbs_Arc);
    offset.Perform(isOuter ? -width : width);
    const ShapeMap wires = SubShapes(offset.IsDone() ? offset.Shape() : TopoDS_Shape(), TopAbs_WIRE);
    if (wires.Extent() != 1) {
        return Out::Failure(failure);
    }
    const BRepBuilderAPI_MakeFace first(plane_, line_, true);
    const BRepBuilderAPI_MakeFace second(plane_, TopoDS::Wire(wires.FindKey(1)), true);
    if (!first.IsDone() || !second.IsDone()) {
        return Out::Failure(failure);
    }
    const auto& big = isOuter ? first : second;
    const auto& small = isOuter ? second : first;
    BRepBuilderAPI_MakeFace ring(plane_, BRepTools::OuterWire(big.Face()), true);
    ring.Add(TopoDS::Wire(BRepTools::OuterWire(small.Face()).Reversed()));
    if (!ring.IsDone()) {
        return Out::Failure(failure);
    }
    return Out::Success(WrapShape(ring.Face()));
}

} // namespace

Result<LipShapes> MakeLip(const Shape& body, const LipSpec& given) {
    return Guarded("The lip could not be built", [&]() { return LipMaking(body, given).Run(); });
}

Change MakeRest(const Shape& body, const RestSpec& spec) {
    return Guarded("The rest could not be built", [&]() -> Change {
        const auto plane = PlaneOf(UnwrapShape(spec.faces));
        if (!plane) {
            return Change::Failure("The top of the rest must be flat");
        }
        if (spec.thickness <= 0.0 || spec.draftDegrees < 0.0 || spec.draftDegrees > 30.0) {
            return Change::Failure("The rest needs a wall thickness, and a draft angle between 0 and 30 degrees");
        }
        const gp_Dir down = ToDirection(spec.direction);
        const auto block = ExtrudeToNext(spec.faces, spec.direction, body, false, -spec.draftDegrees);
        if (!block) {
            return Change::Failure("The wall does not close off the whole landing in this direction");
        }
        Pieces add;
        Pieces cut;
        add.Add(block);
        if (spec.clearAbove) {
            // Only what stands right on the landing, and not a wall further away.
            if (const auto over = ExtrudeToNext(spec.faces, Times(down.Reversed(), 1.0), body, true)) {
                cut.Add(over);
            }
        }
        if (spec.hollow) {
            const auto joined = KernelAdapter::Boolean(body, block.value, BooleanOp::Fuse);
            if (!joined) {
                return Change::Failure(joined.error);
            }
            const ShapeMap faces = SubShapes(UnwrapShape(spec.faces), TopAbs_FACE);
            for (int i = 1; i <= faces.Extent(); ++i) {
                const TopoDS_Face face = TopoDS::Face(faces.FindKey(i));
                if (SubShapes(face, TopAbs_WIRE).Extent() != 1) {
                    return Change::Failure("A hollow rest cannot have an opening in its top");
                }
                // The slanted walls are further out at the depth where the space begins.
                const double inwards = spec.thickness / std::cos(spec.draftDegrees * kRadians) -
                                       spec.thickness * std::tan(spec.draftDegrees * kRadians);
                BRepOffsetAPI_MakeOffset offset(BRepTools::OuterWire(face), GeomAbs_Intersection);
                offset.Perform(-inwards);
                const ShapeMap wires = SubShapes(offset.IsDone() ? offset.Shape() : TopoDS_Shape(), TopAbs_WIRE);
                if (wires.Extent() != 1) {
                    return Change::Failure("The rest is too small to be hollow with this wall thickness");
                }
                const BRepBuilderAPI_MakeFace inner(*plane, TopoDS::Wire(wires.FindKey(1)), true);
                gp_Trsf lower;
                lower.SetTranslation(gp_Vec(down) * spec.thickness);
                const auto space = ExtrudeToNext(WrapShape(inner.Face().Moved(TopLoc_Location(lower))), spec.direction,
                                                 joined.value, true, -spec.draftDegrees);
                if (!space) {
                    return Change::Failure("The rest is too low to be hollow with this wall thickness");
                }
                cut.Add(space);
            }
        }
        return Changed(add, cut, 0.0);
    });
}

} // namespace spark3d::kernel
