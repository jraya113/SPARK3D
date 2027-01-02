// Slides for openings in the side of a molded part, and the runner that fills the mold.
#include "spark3d/kernel/mold_slides.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepGProp_Face.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepTools.hxx>
#include <Bnd_Box.hxx>
#include <IntCurvesFace_ShapeIntersector.hxx>
#include <Standard_Failure.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Ax3.hxx>
#include <gp_Dir.hxx>
#include <gp_Lin.hxx>
#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>
#include <optional>
#include <exception>
#include <set>
#include <string>

namespace spark3d::kernel {

namespace {

constexpr double kSame = 1.0e-3; // Points this close, in mm, are one
constexpr const char* kNoSlide = "The slide could not be made. Try another margin around the openings";
constexpr const char* kNoRunner = "The runner could not be cut out of the mold";

struct Stop {
    std::string reason;
};
[[noreturn]] void Fail(const std::string& reason) {
    throw Stop{reason};
}
template <typename T>
T Need(const Result<T>& result, const char* reason) {
    if (!result) {
        Fail(reason);
    }
    return result.value;
}

Vec3 Add(const Vec3& a, const Vec3& b, double s = 1.0) {
    return {a.x + s * b.x, a.y + s * b.y, a.z + s * b.z};
}
double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
double Norm(const Vec3& a) {
    return std::sqrt(Dot(a, a));
}
Vec3 Unit(const Vec3& a) {
    const double length = Norm(a);
    if (!(length > 1.0e-12)) {
        Fail("A direction has no length");
    }
    return Add({}, a, 1.0 / length);
}
gp_Dir DirOf(const Vec3& v) {
    return {v.x, v.y, v.z};
}
gp_Pnt PointOf(const Vec3& v) {
    return {v.x, v.y, v.z};
}

double VolumeOf(const Shape& shape) {
    const auto volume = KernelAdapter::ComputeVolume(shape);
    return volume ? volume.value : 0.0;
}

/// Volume that two solids share, or 0.
double Shared(const Shape& a, const Shape& b) {
    const auto overlap = KernelAdapter::SolidsOverlap(a, b);
    if (!overlap || !overlap.value) {
        return 0.0;
    }
    const auto common = KernelAdapter::Boolean(a, b, BooleanOp::Common);
    return common ? VolumeOf(common.value) : 0.0;
}

/// Takes `tool` away from a piece of the mold, which has to stay in one piece.
Shape CutOne(const Shape& from, const Shape& tool, const char* reason) {
    const Shape rest = Need(KernelAdapter::Boolean(from, tool, BooleanOp::Cut), reason);
    const auto report = KernelAdapter::Validate(rest);
    if (!report.isValid || report.solidCount != 1) {
        Fail(reason);
    }
    return Need(LargestSolid(rest), reason);
}

double DistanceTo(const Shape& shape, const Vec3& point) {
    BRepExtrema_DistShapeShape distance(OcctShape(shape), BRepBuilderAPI_MakeVertex(PointOf(point)).Vertex());
    return distance.IsDone() ? distance.Value() : std::numeric_limits<double>::max();
}

// --- Slides ---

/// True when nothing of the face looks against `out`, so a slide that touches it can leave that way.
bool LetsGo(const TopoDS_Face& face, const Vec3& out) {
    double uLow = 0.0;
    double uHigh = 0.0;
    double vLow = 0.0;
    double vHigh = 0.0;
    BRepTools::UVBounds(face, uLow, uHigh, vLow, vHigh);
    const BRepGProp_Face surface(face); // Takes the orientation of the face into account
    constexpr int kSteps = 8;
    for (int i = 0; i <= kSteps; ++i) {
        for (int k = 0; k <= kSteps; ++k) {
            gp_Pnt at;
            gp_Vec normal;
            surface.Normal(uLow + (uHigh - uLow) * i / kSteps, vLow + (vHigh - vLow) * k / kSteps, at, normal);
            if (normal.Magnitude() > 1.0e-12 && normal.Normalized().Dot(gp_Vec(DirOf(out))) < -1.0e-4) {
                return false;
            }
        }
    }
    return true;
}

/// The faces of a part, and which of them share an edge.
struct PartFaces {
    std::vector<int> numbers; // As KernelAdapter counts them
    std::vector<TopoDS_Face> faces;

    explicit PartFaces(const Shape& part) {
        for (const auto& info : KernelAdapter::EnumerateFaces(part)) {
            const auto face = KernelAdapter::GetFaceSubShape(part, info.index);
            if (face && OcctShape(face.value).ShapeType() == TopAbs_FACE) {
                numbers.push_back(info.index);
                faces.push_back(TopoDS::Face(OcctShape(face.value)));
            }
        }
    }

    [[nodiscard]] std::vector<std::size_t> With(const TopoDS_Shape& edge) const {
        std::vector<std::size_t> found;
        for (std::size_t i = 0; i < faces.size(); ++i) {
            for (TopExp_Explorer it(faces[i], TopAbs_EDGE); it.More(); it.Next()) {
                if (it.Current().IsSame(edge)) {
                    found.push_back(i);
                    break;
                }
            }
        }
        return found;
    }
};

struct Opening {
    Vec3 out{};
    std::vector<int> walls; // The faces of the part inside the openings
    std::vector<TopoDS_Wire> rims;
};

std::vector<TopoDS_Wire> RimsOf(const TopoDS_Face& face) {
    const TopoDS_Wire outer = BRepTools::OuterWire(face);
    std::vector<TopoDS_Wire> rims;
    for (TopExp_Explorer it(face, TopAbs_WIRE); it.More(); it.Next()) {
        if (!it.Current().IsSame(outer)) {
            rims.push_back(TopoDS::Wire(it.Current()));
        }
    }
    return rims;
}

/// What lies behind the openings of a face, as far as a slide that leaves along `out` can form it.
std::optional<std::vector<int>> WallsBehind(const PartFaces& part, std::size_t start,
                                            const std::vector<TopoDS_Wire>& rims, const Vec3& out) {
    std::set<std::size_t> walls;
    std::vector<std::size_t> next;
    for (const auto& rim : rims) {
        for (TopExp_Explorer it(rim, TopAbs_EDGE); it.More(); it.Next()) {
            for (const std::size_t i : part.With(it.Current())) {
                if (i == start) {
                    continue;
                }
                if (!LetsGo(part.faces[i], out)) {
                    return std::nullopt;
                }
                if (walls.insert(i).second) {
                    next.push_back(i);
                }
            }
        }
    }
    while (!next.empty()) {
        const TopoDS_Face face = part.faces[next.back()];
        next.pop_back();
        for (TopExp_Explorer it(face, TopAbs_EDGE); it.More(); it.Next()) {
            for (const std::size_t i : part.With(it.Current())) {
                // The far side of the wall looks the other way. The opening ends there.
                if (i != start && !walls.contains(i) && LetsGo(part.faces[i], out)) {
                    walls.insert(i);
                    next.push_back(i);
                }
            }
        }
    }
    std::vector<int> numbers;
    for (const std::size_t i : walls) {
        numbers.push_back(part.numbers[i]);
    }
    return numbers;
}

Opening FindOpening(const Shape& part, const PartFaces& faces, int number, const Vec3& pull) {
    const auto found = std::find(faces.numbers.begin(), faces.numbers.end(), number);
    if (found == faces.numbers.end()) {
        Fail("A face for a slide is gone");
    }
    const auto start = static_cast<std::size_t>(found - faces.numbers.begin());
    const auto infos = KernelAdapter::EnumerateFaces(part);
    const auto info = std::find_if(infos.begin(), infos.end(), [&](const FaceInfo& f) { return f.index == number; });
    if (info == infos.end() || info->surfaceType != FaceSurfaceType::Plane) {
        Fail("A slide needs a flat face around the opening");
    }
    const Vec3 normal = Unit(info->normal);
    if (std::abs(Dot(normal, pull)) > 0.5) {
        Fail("The face for a slide has to be on the side of the part, not where the mold opens");
    }
    Opening opening;
    opening.rims = RimsOf(faces.faces[start]);
    if (opening.rims.empty()) {
        Fail("The face for a slide has no opening in it");
    }
    // Straight across the mold when that works. An opening in a slanted wall may want to leave at a right angle to it.
    for (const Vec3& out : {Unit(Add(normal, pull, -Dot(normal, pull))), normal}) {
        if (auto walls = WallsBehind(faces, start, opening.rims, out)) {
            opening.out = out;
            opening.walls = std::move(*walls);
            return opening;
        }
    }
    Fail("The opening gets wider behind the face, or runs at an angle, so no slide can leave it");
}

Shape BoxIn(const gp_Trsf& toWorld, const gp_Pnt& low, const gp_Pnt& high) {
    return FromOcctShape(BRepBuilderAPI_Transform(BRepPrimAPI_MakeBox(low, high).Shape(), toWorld, true).Shape());
}

/// The part of the slide in front of the face, from the openings to the outside of the block.
Shape HeadOf(const Shape& part, const Shape& filled, const Shape& block, int number, const Opening& opening,
             const Vec3& pull, double margin) {
    const Vec3 up = Unit(Add(pull, opening.out, -Dot(pull, opening.out)));
    gp_Trsf toFrame;
    toFrame.SetTransformation(gp_Ax3(gp_Pnt(0, 0, 0), DirOf(opening.out), DirOf(up)));
    const gp_Trsf toWorld = toFrame.Inverted();

    Bnd_Box rim;
    for (const auto& wire : opening.rims) {
        BRepBndLib::AddOptimal(BRepBuilderAPI_Transform(wire, toFrame, true).Shape(), rim, false, false);
    }
    const gp_Pnt low = rim.CornerMin();
    const gp_Pnt high = rim.CornerMax();
    const double uLow = low.X() - margin;
    const double uHigh = high.X() + margin;
    const double vLow = low.Y() - margin;
    const double vHigh = high.Y() + margin;

    // How far out the face reaches within that rectangle. It may lean.
    const auto infos = KernelAdapter::EnumerateFaces(part);
    const auto info = std::find_if(infos.begin(), infos.end(), [&](const FaceInfo& f) { return f.index == number; });
    const gp_Pnt on = PointOf(info->centroid).Transformed(toFrame);
    const gp_Vec normal = gp_Vec(DirOf(info->normal)).Transformed(toFrame);
    double first = std::numeric_limits<double>::max();
    double last = -first;
    for (const double u : {uLow, uHigh}) {
        for (const double v : {vLow, vHigh}) {
            const double w = on.Z() - (normal.X() * (u - on.X()) + normal.Y() * (v - on.Y())) / normal.Z();
            first = std::min(first, w);
            last = std::max(last, w);
        }
    }
    Bnd_Box around;
    BRepBndLib::Add(BRepBuilderAPI_Transform(OcctShape(block), toFrame, true).Shape(), around, false);
    const double far = around.CornerMax().Z() + 1.0;

    const Shape way = BoxIn(toWorld, {uLow, vLow, last}, {uHigh, vHigh, far});
    if (Shared(way, filled) > 1.0e-6 * VolumeOf(filled)) {
        Fail("The part is in the way of a slide. Use a smaller margin around the openings");
    }
    const Shape whole = last - first > kSame ? BoxIn(toWorld, {uLow, vLow, first}, {uHigh, vHigh, far}) : way;
    const Shape inBlock = Need(KernelAdapter::Boolean(whole, block, BooleanOp::Common), kNoSlide);
    return Need(LargestSolid(Need(KernelAdapter::Boolean(inBlock, filled, BooleanOp::Cut), kNoSlide)), kNoSlide);
}

SlideMold WithSlides(const Shape& given, MoldSpec spec, const SlideSpec& slides) {
    if (!(slides.margin > 0.0)) {
        Fail("The margin around the openings must be larger than zero");
    }
    const Shape part = spec.shrinkage == 0.0
                           ? given
                           : Need(ScaleShape(given, {}, 1.0 + spec.shrinkage / 100.0), "The shrinkage does not work");
    spec.shrinkage = 0.0;
    const Vec3 pull = Unit(spec.pull);
    const PartFaces faces(part);
    std::vector<Opening> openings;
    std::vector<int> walls;
    for (const int number : slides.faces) {
        openings.push_back(FindOpening(part, faces, number, pull));
        for (const int wall : openings.back().walls) {
            if (std::find(walls.begin(), walls.end(), wall) != walls.end()) {
                Fail("Two slides would form the same opening. Select only one side of it");
            }
            walls.push_back(wall);
        }
    }
    constexpr const char* kNotClosed = "An opening could not be closed for its slide";
    const Shape filled = Need(KernelAdapter::DeleteFaceAndHeal(part, walls), kNotClosed);
    if (VolumeOf(filled) <= VolumeOf(part)) {
        Fail(kNotClosed);
    }

    SlideMold mold;
    auto halves = SplitMold(filled, spec);
    if (!halves) {
        Fail(halves.error);
    }
    mold.halves = std::move(halves.value);
    const auto bounds = Need(
        KernelAdapter::ComputeBoundingBox(Need(MakeCompound({mold.halves.cavity, mold.halves.core}), kNoSlide)), kNoSlide);
    // Only for a pull along an axis is this the block itself. Otherwise the slide ends a little outside of it.
    const Shape block =
        Need(KernelAdapter::MakeBox(bounds.SizeX(), bounds.SizeY(), bounds.SizeZ(), bounds.min), kNoSlide);
    for (std::size_t i = 0; i < openings.size(); ++i) {
        const auto& opening = openings[i];
        const Shape head = HeadOf(part, filled, block, slides.faces[i], opening, pull, slides.margin);
        std::vector<Shape> pieces{head};
        const Shape closed = Need(KernelAdapter::DeleteFaceAndHeal(part, opening.walls), kNotClosed);
        pieces.push_back(Need(KernelAdapter::Boolean(closed, part, BooleanOp::Cut), kNotClosed));
        const Shape slide = Need(UniteSolids(pieces), kNoSlide);
        const auto report = KernelAdapter::Validate(slide);
        if (!report.isValid || report.solidCount != 1) {
            Fail(kNoSlide);
        }
        for (const auto& other : mold.slides) {
            if (Shared(other.shape, slide) > 0.0) {
                Fail("Two slides run into each other. Use a smaller margin around the openings");
            }
        }
        for (Shape* half : {&mold.halves.cavity, &mold.halves.core}) {
            if (Shared(*half, head) > 0.0) {
                *half = CutOne(*half, head, "A slide would cut the mold apart. Make the block larger");
            }
        }
        mold.slides.push_back({slide, opening.out});
    }
    return mold;
}

// --- Runner ---

struct Node {
    Vec3 at{};
    std::vector<std::size_t> lines;
};

/// Cuts the runner of a mold into its halves
class RunnerMaking {
public:
    RunnerMaking(SlideMold mold, const Shape& part, const Vec3& pullGiven, const RunnerSpec& spec)
        : mold_(std::move(mold)), part_(part), pullGiven_(pullGiven), spec_(spec) {}

    SlideMold Run();

private:
    void ReadNodes();
    void MakeChannels();
    SlideMold CutChannels();

    SlideMold mold_;
    const Shape& part_;
    const Vec3& pullGiven_;
    const RunnerSpec& spec_;
    Vec3 pull_;
    std::vector<Node> nodes_;
    std::vector<std::array<std::size_t, 2>> ends_;
    std::vector<bool> atPart_;
    std::optional<std::size_t> sprue_;
    double top_ = 0.0;
    std::vector<Shape> channels_;
    std::vector<Shape> tips_;
    double radius_ = 0.0;
};

SlideMold RunnerMaking::Run() {
    if (!(spec_.diameter > 0.0) || !(spec_.gateDiameter > 0.0) || !(spec_.gateLength > 0.0) || !(spec_.nozzle > 0.0)) {
        Fail("The sizes of the runner must be larger than zero");
    }
    if (spec_.gateDiameter > spec_.diameter) {
        Fail("The gate cannot be wider than the runner");
    }
    if (spec_.lines.empty()) {
        Fail("Select a sketch with the lines of the runner");
    }
    pull_ = Unit(pullGiven_);
    ReadNodes();

    MakeChannels();
    return CutChannels();
}

void RunnerMaking::ReadNodes() {
    for (std::size_t i = 0; i < spec_.lines.size(); ++i) {
        const auto& [from, to] = spec_.lines[i];
        if (Norm(Add(to, from, -1.0)) < kSame) {
            Fail("A line of the runner has no length");
        }
        std::array<std::size_t, 2> pair{};
        for (std::size_t k = 0; k < 2; ++k) {
            const Vec3& at = k == 0 ? from : to;
            auto node = std::find_if(nodes_.begin(), nodes_.end(),
                                     [&](const Node& n) { return Norm(Add(n.at, at, -1.0)) < kSame; });
            if (node == nodes_.end()) {
                node = nodes_.insert(nodes_.end(), Node{at, {}});
            }
            node->lines.push_back(i);
            pair[k] = static_cast<std::size_t>(node - nodes_.begin());
        }
        ends_.push_back(pair);
    }

    atPart_ = std::vector<bool>(nodes_.size(), false);
    int gates = 0;
    for (std::size_t n = 0; n < nodes_.size(); ++n) {
        if (nodes_[n].lines.size() != 1) {
            continue;
        }
        atPart_[n] = DistanceTo(part_, nodes_[n].at) < 0.01;
        if (atPart_[n]) {
            ++gates;
        } else if (sprue_) {
            Fail("Only one end of the runner may be away from the part. The sprue goes there");
        } else {
            sprue_ = n;
        }
    }
    if (gates == 0) {
        Fail("The runner has to end on the part");
    }
    if (!sprue_) {
        Fail("One end of the runner has to be away from the part, for the sprue");
    }

    const auto bounds = Need(KernelAdapter::ComputeBoundingBox(mold_.halves.cavity), kNoRunner);
    top_ = -std::numeric_limits<double>::max();
    for (const double x : {bounds.min.x, bounds.max.x}) {
        for (const double y : {bounds.min.y, bounds.max.y}) {
            for (const double z : {bounds.min.z, bounds.max.z}) {
                top_ = std::max(top_, Dot({x, y, z}, pull_));
            }
        }
    }
}

void RunnerMaking::MakeChannels() {
    radius_ = 0.5 * spec_.diameter;
    for (std::size_t n = 0; n < nodes_.size(); ++n) {
        if (!atPart_[n]) {
            channels_.push_back(Need(KernelAdapter::MakeSphere(radius_, nodes_[n].at), kNoRunner));
        }
    }
    for (const auto& pair : ends_) {
        const bool first = atPart_[pair[0]];
        const bool second = atPart_[pair[1]];
        if (first && second) {
            Fail("One end of the runner has to be away from the part, for the sprue");
        }
        const Vec3 from = nodes_[first ? pair[1] : pair[0]].at;
        const Vec3 to = nodes_[first ? pair[0] : pair[1]].at;
        const Vec3 along = Unit(Add(to, from, -1.0));
        double length = Norm(Add(to, from, -1.0));
        const bool gate = first || second;
        if (gate) { // Up to where the line first meets the part
            IntCurvesFace_ShapeIntersector hit;
            hit.Load(OcctShape(part_), 1.0e-6);
            hit.Perform(gp_Lin(PointOf(from), DirOf(along)), 0.0, length + 0.01);
            for (int i = 1; hit.IsDone() && i <= hit.NbPnt(); ++i) {
                length = std::min(length, hit.WParameter(i));
            }
            if (length < spec_.gateLength + 0.5 * spec_.diameter) {
                Fail("The runner is too short for its gate");
            }
        }
        for (int step = 1; step < 8; ++step) {
            const Vec3 at = Add(from, along, length * step / 8.0);
            if (DistanceTo(mold_.halves.cavity, at) > 0.01 || DistanceTo(mold_.halves.core, at) > 0.01) {
                Fail("The runner has to lie where the two halves of the mold meet, inside the block. Draw its "
                     "sketch at the height of the parting line");
            }
        }
        const double wide = gate ? length - spec_.gateLength : length;
        channels_.push_back(Need(KernelAdapter::MakeCylinder(radius_, wide, {from, along}), kNoRunner));
        if (gate) {
            // Goes a little into the part, which may be round, and keeps only what is in front of it.
            const Vec3 start = Add(from, along, wide - 0.25 * radius_);
            const auto tip = Need(KernelAdapter::MakeCylinder(0.5 * spec_.gateDiameter,
                                                              spec_.gateLength + 0.25 * radius_ + spec_.gateDiameter,
                                                              {start, along}),
                                  kNoRunner);
            const auto outside = Need(KernelAdapter::Boolean(tip, part_, BooleanOp::Cut), kNoRunner);
            std::optional<Shape> nearest;
            for (TopExp_Explorer it(OcctShape(outside), TopAbs_SOLID); it.More(); it.Next()) {
                const Shape piece = FromOcctShape(it.Current());
                if (DistanceTo(piece, start) < kSame) {
                    nearest = piece;
                }
            }
            if (!nearest) {
                Fail(kNoRunner);
            }
            tips_.push_back(*nearest);
        }
    }
}

SlideMold RunnerMaking::CutChannels() {
    const Vec3 foot = nodes_[*sprue_].at;
    const double height = top_ - Dot(foot, pull_);
    const double nozzle = 0.5 * spec_.nozzle;
    if (height > kSame) {
        const double taper = std::tan(1.5 * std::numbers::pi / 180.0);
        channels_.push_back(
            Need(KernelAdapter::MakeCone(nozzle + taper * height, nozzle - taper, height + 1.0, {foot, pull_}), kNoRunner));
    }
    const Shape channel = Need(UniteSolids(channels_), kNoRunner);
    if (Shared(channel, part_) > 0.0) {
        Fail("The runner or its sprue runs into the part. Keep it farther away, or make it thinner");
    }
    const double around = 1.2 * std::max(radius_, nozzle + std::tan(1.5 * std::numbers::pi / 180.0) * height);
    const Vec3 across = Unit(std::abs(pull_.z) < 0.9 ? Vec3{-pull_.y, pull_.x, 0.0} : Vec3{pull_.z, 0.0, -pull_.x});
    const Vec3 other{pull_.y * across.z - pull_.z * across.y, pull_.z * across.x - pull_.x * across.z,
                     pull_.x * across.y - pull_.y * across.x};
    for (int i = 0; i < 8; ++i) {
        const double angle = 0.25 * std::numbers::pi * i;
        const Vec3 rim = Add(Add(foot, across, around * std::cos(angle)), other, around * std::sin(angle));
        if (DistanceTo(mold_.halves.cavity, rim) > 0.01) {
            Fail("The sprue comes out at the side of the block. Keep that end of the runner farther inside, or make "
                 "the block larger");
        }
    }
    std::vector<Shape> all = tips_;
    all.push_back(channel);
    const Shape tool = Need(UniteSolids(all), kNoRunner);
    for (const auto& slide : mold_.slides) {
        if (Shared(slide.shape, tool) > 0.0) {
            Fail("The runner crosses a slide");
        }
    }
    mold_.halves.cavity = CutOne(mold_.halves.cavity, tool, kNoRunner);
    mold_.halves.core = CutOne(mold_.halves.core, tool, kNoRunner);
    return mold_;
}

SlideMold WithRunner(SlideMold mold, const Shape& part, const Vec3& pullGiven, const RunnerSpec& spec) {
    return RunnerMaking(std::move(mold), part, pullGiven, spec).Run();
}

template <typename Make>
Result<SlideMold> Guarded(const Make& make, const char* otherwise) {
    try {
        return Result<SlideMold>::Success(make());
    } catch (const Stop& stop) {
        return Result<SlideMold>::Failure(stop.reason);
    } catch (const Standard_Failure&) {
        return Result<SlideMold>::Failure(otherwise);
    } catch (const std::exception&) {
        return Result<SlideMold>::Failure(otherwise);
    }
}

} // namespace

Result<SlideMold> SplitMoldWithSlides(const Shape& part, const MoldSpec& spec, const SlideSpec& slides) {
    if (slides.faces.empty()) {
        auto halves = SplitMold(part, spec);
        return halves ? Result<SlideMold>::Success({std::move(halves.value), {}}) : Result<SlideMold>::Failure(halves.error);
    }
    return Guarded([&] { return WithSlides(part, spec, slides); }, kNoSlide);
}

Result<SlideMold> CutRunner(const SlideMold& mold, const Shape& part, const Vec3& pull, const RunnerSpec& spec) {
    return Guarded([&] { return WithRunner(mold, part, pull, spec); }, kNoRunner);
}

} // namespace spark3d::kernel
