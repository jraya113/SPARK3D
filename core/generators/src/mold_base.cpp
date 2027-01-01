#include "spark3d/generators/mold_base.hpp"

#include "spark3d/generators/bolts.hpp"
#include "spark3d/kernel/ejector_pins.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <optional>
#include <string>
#include <utility>

namespace spark3d::generators {

namespace {

using kernel::HoleSpec;
using kernel::KernelAdapter;
using kernel::Result;
using kernel::Shape;
using kernel::Vec3;

constexpr double kSame = 1.0e-3;
constexpr double kRest = 5.0;    // Gap below the ejector plate, for dirt
constexpr double kRelief = 6.0;  // Radius of the corners of a pocket, which a cutter cannot make sharp
constexpr double kFitting = 10.0; // How much wider the way to a cooling bore is
constexpr double kEnd = 24.0;    // From the halves to the ends of the plates, for the return pins

double At(const Vec3& v, int axis) {
    return axis == 0 ? v.x : axis == 1 ? v.y : v.z;
}

/// Coordinates of the base: u along its width, v along its length, h the way the mold opens.
struct Frame {
    int u = 0;
    int v = 1;
    int h = 2;
    double sign = 1.0;
    double u0 = 0.0; // Middle of the halves
    double v0 = 0.0;

    [[nodiscard]] Vec3 Point(double a, double b, double c) const {
        std::array<double, 3> p{};
        p[static_cast<std::size_t>(u)] = u0 + a;
        p[static_cast<std::size_t>(v)] = v0 + b;
        p[static_cast<std::size_t>(h)] = sign * c;
        return {p[0], p[1], p[2]};
    }
    [[nodiscard]] Vec3 Way(double a, double b, double c) const {
        std::array<double, 3> p{};
        p[static_cast<std::size_t>(u)] = a;
        p[static_cast<std::size_t>(v)] = b;
        p[static_cast<std::size_t>(h)] = sign * c;
        return {p[0], p[1], p[2]};
    }
    [[nodiscard]] double U(const Vec3& p) const { return At(p, u) - u0; }
    [[nodiscard]] double V(const Vec3& p) const { return At(p, v) - v0; }
    [[nodiscard]] double H(const Vec3& p) const { return sign * At(p, h); }
};

/// One half of the mold as a block, from its back to where the halves meet.
struct Block {
    double halfU = 0.0;
    double halfV = 0.0;
    double back = 0.0;
    double front = 0.0;
    double farthest = 0.0; // What stands out over the front
};

/// The circles where bores come out of a half.
struct Opening {
    double u = 0.0;
    double v = 0.0;
    double h = 0.0;
    double diameter = 0.0;
};

struct Half {
    Block block;
    std::vector<Opening> back;
    std::vector<Opening> sideU; // On the sides across the width
    std::vector<Opening> sideV;
};

/// `way` is 1 for the cavity, whose back is on top, and -1 for the core.
Result<Half> Read(const Shape& shape, const Frame& frame, double way) {
    using Out = Result<Half>;
    const auto box = KernelAdapter::ComputeBoundingBox(shape);
    if (!box) {
        return Out::Failure(box.error);
    }
    Half half;
    Block& block = half.block;
    block.halfU = 0.5 * std::abs(frame.U(box.value.max) - frame.U(box.value.min));
    block.halfV = 0.5 * std::abs(frame.V(box.value.max) - frame.V(box.value.min));
    const double low = std::min(frame.H(box.value.min), frame.H(box.value.max));
    const double high = std::max(frame.H(box.value.min), frame.H(box.value.max));
    block.back = way > 0.0 ? high : low;
    block.farthest = way > 0.0 ? low : high;
    // The upright edges in the corners of the block end where the halves meet.
    const auto edges = KernelAdapter::EnumerateEdges(shape);
    int corners = 0;
    std::optional<double> front;
    for (const auto& edge : edges) {
        const auto inCorner = [&](const Vec3& p) {
            return std::abs(std::abs(frame.U(p)) - block.halfU) < 0.01 && std::abs(std::abs(frame.V(p)) - block.halfV) < 0.01;
        };
        if (edge.curveType == kernel::EdgeCurveType::Line && inCorner(edge.start) && inCorner(edge.end) &&
            std::abs(frame.H(edge.end) - frame.H(edge.start)) > kSame) {
            const double end = way > 0.0 ? std::min(frame.H(edge.start), frame.H(edge.end)) : std::max(frame.H(edge.start), frame.H(edge.end));
            if (front && std::abs(*front - end) > 0.01) {
                return Out::Failure("A mold base needs halves that meet in one flat plane at their sides");
            }
            front = end;
            ++corners;
        } else if (edge.curveType == kernel::EdgeCurveType::Circle && edge.closed) {
            const Opening opening{frame.U(edge.center), frame.V(edge.center), frame.H(edge.center), 2.0 * edge.radius};
            const Vec3 axis = edge.axis;
            if (std::abs(At(axis, frame.h)) > 0.999 && std::abs(opening.h - block.back) < 0.01) {
                half.back.push_back(opening);
            } else if (std::abs(At(axis, frame.u)) > 0.999 && std::abs(std::abs(opening.u) - block.halfU) < 0.01) {
                half.sideU.push_back(opening);
            } else if (std::abs(At(axis, frame.v)) > 0.999 && std::abs(std::abs(opening.v) - block.halfV) < 0.01) {
                half.sideV.push_back(opening);
            }
        }
    }
    if (corners != 4) {
        return Out::Failure("A mold base needs the cavity and core of a mold, each cut from a block");
    }
    block.front = *front;
    return Out::Success(std::move(half));
}

/// The rules for what the makers choose themselves. They grow with the width.
struct Rules {
    double pillar = 0.0;
    double bush = 0.0; // Its outside
    double strip = 0.0; // Beside the halves, for pillars, spacers and screws
    BoltSize screw;
    kernel::EjectorSize returnPin{};
};
Rules RulesFor(double width) {
    Rules rules;
    rules.pillar = 2.0 * std::round(width / 22.0);
    rules.bush = 2.0 * std::round(0.7 * rules.pillar);
    rules.strip = rules.bush + 16.0;
    const double thread = width < 200.0 ? 10.0 : width < 300.0 ? 12.0 : width < 450.0 ? 16.0 : 20.0;
    if (const auto* size = FindBoltSize(thread)) {
        rules.screw = *size;
    }
    const double pin = width < 200.0 ? 8.0 : width < 350.0 ? 12.0 : 16.0;
    rules.returnPin = *std::ranges::find(kernel::kEjectorSizes, pin, &kernel::EjectorSize::diameter);
    return rules;
}

bool Holds(double width, double length, const Block& block) {
    return width >= 2.0 * (block.halfU + RulesFor(width).strip) - kSame && length >= 2.0 * (block.halfV + kEnd) - kSame;
}

/// A plate while its holes are collected.
struct Plate {
    std::string name;
    Shape shape;
    std::vector<HoleSpec> holes;
};

class Builder {
public:
    Builder(const Shape& core, const Shape& cavity, const MoldBaseSpec& spec) : core_(core), cavity_(cavity), spec_(spec) {}

    Result<MoldBase> Build();

private:
    friend class MoldPlates; // Makes the plates and standard parts of a mold base
    [[nodiscard]] Shape Box(double halfU, double halfV, double from, double to, double u = 0.0, double v = 0.0) const {
        const Vec3 a = frame_.Point(u - halfU, v - halfV, from);
        const Vec3 b = frame_.Point(u + halfU, v + halfV, to);
        return Keep(KernelAdapter::MakeBox(std::abs(b.x - a.x), std::abs(b.y - a.y), std::abs(b.z - a.z),
                                           {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}));
    }
    [[nodiscard]] Shape Rod(double u, double v, double from, double to, double diameter) const {
        return Keep(KernelAdapter::MakeCylinder(0.5 * diameter, std::abs(to - from),
                                                {frame_.Point(u, v, from), frame_.Way(0.0, 0.0, to > from ? 1.0 : -1.0)}));
    }
    [[nodiscard]] Shape Keep(Result<Shape> shape) const {
        if (!shape) {
            error_ = shape.error;
            return {};
        }
        return std::move(shape.value);
    }
    [[nodiscard]] Shape Join(const std::vector<Shape>& shapes) const { return error_.empty() ? Keep(kernel::UniteSolids(shapes)) : Shape{}; }
    [[nodiscard]] Shape Cut(const Shape& shape, const Shape& tool) const {
        return error_.empty() ? Keep(KernelAdapter::Boolean(shape, tool, kernel::BooleanOp::Cut)) : Shape{};
    }

    /// A hole from height `from` to `to`, optionally with a wider part where it starts.
    void Drill(Plate& plate, double u, double v, double from, double to, double diameter, double wide = 0.0, double wideDepth = 0.0) const {
        HoleSpec hole;
        hole.axis = {frame_.Point(u, v, from), frame_.Way(0.0, 0.0, to > from ? 1.0 : -1.0)};
        hole.diameter = diameter;
        hole.depth = std::abs(to - from);
        if (wide > diameter && wideDepth > 0.0) {
            hole.type = kernel::HoleType::Counterbore;
            hole.cboreDiameter = wide;
            hole.cboreDepth = wideDepth;
        }
        plate.holes.push_back(hole);
    }
    /// " 246 x 296 x 35", so that the plates can be ordered.
    [[nodiscard]] std::string SizeText(const Shape& shape) const {
        const auto box = KernelAdapter::ComputeBoundingBox(shape);
        if (!box) {
            return {};
        }
        std::string text;
        for (const int axis : {frame_.u, frame_.v, frame_.h}) {
            const long tenths = std::lround(10.0 * (At(box.value.max, axis) - At(box.value.min, axis)));
            text += (text.empty() ? " " : " x ") + std::to_string(tenths / 10) + (tenths % 10 == 0 ? "" : "." + std::to_string(tenths % 10));
        }
        return text;
    }
    void Add(std::string name, Shape shape) { base_.parts.push_back({std::move(name), std::move(shape)}); }
    /// Adds a screw whose head stands at `head` and which points along `way`.
    void Screw(const BoltSize& size, double u, double v, double head, double way, double length) {
        const auto bolt = MakeBolt(size, BoltHead::Socket, length);
        const auto placed = bolt ? kernel::PlaceOnFrame(bolt.value, kernel::Plane3{frame_.Point(u, v, head), frame_.Way(0.0, 0.0, -way), frame_.Way(1.0, 0.0, 0.0)}) : bolt;
        Add("Screw " + BoltThreadName(size) + " x " + BoltLengthText(size, length), Keep(placed));
    }
    [[nodiscard]] std::string ChooseSize();
    [[nodiscard]] std::string UseSize(double width, double length);
    [[nodiscard]] std::vector<Opening> Guides() const;
    [[nodiscard]] double EjectorHalf() const { return halfW_ - rules_.strip + 1.0; } // Half the width of the ejector plates
    [[nodiscard]] double ReturnPinU() const { return EjectorHalf() - 0.5 * rules_.returnPin.headDiameter - 4.0; }
    [[nodiscard]] std::optional<double> ScrewPlace(const std::vector<Opening>& bores, double from, double to) const;

    const Shape& core_;
    const Shape& cavity_;
    const MoldBaseSpec& spec_;
    Frame frame_;
    Half low_; // The core
    Half high_;
    Rules rules_;
    double screwA_ = 0.0; // Where the screws of the plate around the cavity stand along the length
    double screwB_ = 0.0;
    double halfW_ = 0.0;
    double halfL_ = 0.0;
    MoldBase base_;
    mutable std::string error_;
};

std::string Builder::ChooseSize() {
    const Block& block = low_.block;
    if (spec_.width > 0.0 || spec_.length > 0.0) {
        return UseSize(spec_.width, spec_.length);
    }
    std::vector<MoldBaseSize> sizes;
    for (const auto& size : MoldBaseSizes()) {
        sizes.push_back(size);
        sizes.push_back({size.length, size.width});
    }
    std::ranges::stable_sort(sizes, {}, [](const MoldBaseSize& size) { return size.width * size.length; });
    std::string problem = "No common mold base is large enough for these halves. Set a width and a length";
    for (const auto& size : sizes) {
        if (Holds(size.width, size.length, block)) {
            problem = UseSize(size.width, size.length);
            if (problem.empty()) {
                break;
            }
        }
    }
    return problem;
}

/// Why this size does not work, or nothing.
std::string Builder::UseSize(double width, double length) {
    const Block& block = low_.block;
    if (!Holds(width, length, block)) {
        double needed = std::ceil(2.0 * block.halfU);
        while (needed < 5000.0 && !Holds(needed, 5000.0, block)) {
            needed += 1.0;
        }
        return "The mold base is too small. These halves need at least " + std::to_string(std::lround(needed)) + " mm across the guides and " +
               std::to_string(std::lround(std::ceil(2.0 * (block.halfV + kEnd) - kSame))) + " mm along them";
    }
    base_.width = width;
    base_.length = length;
    halfW_ = 0.5 * width;
    halfL_ = 0.5 * length;
    rules_ = RulesFor(width);
    if (rules_.screw.diameter <= 0.0) {
        return "There is no screw for this mold base";
    }
    const auto guides = Guides();
    for (const Half* half : {&low_, &high_}) {
        const Block& own = half->block;
        for (const auto* bores : {&half->sideU, &half->sideV}) {
            const bool alongU = bores == &half->sideU;
            for (const auto& bore : *bores) {
                const double wide = bore.diameter + kFitting;
                if (std::abs(bore.h - own.back) < 0.5 * wide + 2.0 || std::abs(bore.h - own.front) < 0.5 * wide + 2.0) {
                    return "A cooling bore is too close to the edge of its plate. Make the halves thicker, or move the bore";
                }
                const bool meetsGuide = std::ranges::any_of(guides, [&](const Opening& guide) {
                    return std::abs(alongU ? guide.v - bore.v : guide.u - bore.u) < 0.5 * (wide + guide.diameter) + 2.0;
                });
                const bool meetsPin = half == &low_ && !alongU && std::abs(std::abs(bore.u) - ReturnPinU()) < 0.5 * (wide + rules_.returnPin.diameter) + 2.0;
                if (meetsGuide || meetsPin) {
                    return "A cooling bore meets a guide. Turn the mold base, take a larger one, or move the bore";
                }
            }
        }
    }
    const auto place = [this](const Half& half) {
        return ScrewPlace(half.sideU, std::min(half.block.back, half.block.front), std::max(half.block.back, half.block.front));
    };
    const auto placeA = place(high_);
    const auto placeB = place(low_);
    if (!placeA || !placeB) {
        return "The cooling bores leave no room for the screws. Turn the mold base, take a larger one, or use fewer bores";
    }
    screwA_ = *placeA;
    screwB_ = *placeB;
    return {};
}

/// One of the guides stands a little farther in, so that the halves only go together one way.
std::vector<Opening> Builder::Guides() const {
    std::vector<Opening> guides;
    for (const double u : {-1.0, 1.0}) {
        for (const double v : {-1.0, 1.0}) {
            guides.push_back({u * (halfW_ - 0.5 * rules_.strip), v * (halfL_ - 0.5 * rules_.strip - (u > 0.0 && v > 0.0 ? 3.0 : 0.0)), 0.0, rules_.bush + 4.0});
        }
    }
    return guides;
}

/// How far from the middle the four screws of a plate go, clear of the guides and of the bores for cooling.
std::optional<double> Builder::ScrewPlace(const std::vector<Opening>& bores, double from, double to) const {
    const double most = halfL_ - 0.5 * rules_.strip - 0.5 * rules_.bush - 0.5 * rules_.screw.socketDiameter - 4.0;
    std::optional<double> best;
    for (double v = 0.1 * halfL_; v <= most; v += 1.0) {
        const bool clear = std::ranges::none_of(bores, [&](const Opening& bore) {
            const double room = 0.5 * (bore.diameter + kFitting + rules_.screw.diameter) + 3.0;
            return bore.h > from - 10.0 && bore.h < to + 10.0 && std::abs(std::abs(bore.v) - v) < room;
        });
        if (clear && (!best || std::abs(v - 0.5 * halfL_) < std::abs(*best - 0.5 * halfL_))) {
            best = v;
        }
    }
    return best;
}

/// Makes the plates and standard parts of a mold base
class MoldPlates {
public:
    explicit MoldPlates(Builder& builder) : builder_(builder) {}

    Result<MoldBase> Run();

private:
    using Out = Result<MoldBase>;

    std::string SizeStack();
    std::string PlaceGuides();
    std::string PlaceScrews();
    std::string PlacePins();
    std::string FinishPlates();

    Builder& builder_;
    const Block* core_ = nullptr;
    const Block* cavity_ = nullptr;
    double standsOut_ = 0.0;
    double stroke_ = 0.0;
    double behind_ = 0.0;
    double headHeight_ = 0.0;
    double heads_ = 0.0;
    double support_ = 0.0;
    double floor_ = 0.0;
    double bottom_ = 0.0;
    double top_ = 0.0;
    double thickA_ = 0.0;
    double thickB_ = 0.0;
    double strip_ = 0.0;
    double halfEjector_ = 0.0;
    Plate clampTop_;
    Plate plateA_;
    Plate plateB_;
    Plate plateS_;
    Plate retainer_;
    Plate ejector_;
    Plate clampBottom_;
    std::array<Plate, 2> spacers_;
    double guideU_ = 0.0;
    const kernel::EjectorSize* back_ = nullptr;
    double backU_ = 0.0;
    double backV_ = 0.0;
    std::vector<MoldBasePart> parts_;
};

Result<MoldBase> MoldPlates::Run() {
    for (int axis = 0; axis < 3; ++axis) {
        if (std::abs(At(builder_.spec_.pull, axis)) > 0.999 * std::hypot(builder_.spec_.pull.x, builder_.spec_.pull.y, builder_.spec_.pull.z)) {
            builder_.frame_.h = axis;
            builder_.frame_.u = (axis + (builder_.spec_.turned ? 2 : 1)) % 3;
            builder_.frame_.v = (axis + (builder_.spec_.turned ? 1 : 2)) % 3;
            builder_.frame_.sign = At(builder_.spec_.pull, axis) > 0.0 ? 1.0 : -1.0;
        }
    }
    const auto box = KernelAdapter::ComputeBoundingBox(builder_.core_);
    const auto other = KernelAdapter::ComputeBoundingBox(builder_.cavity_);
    if (!box || !other || std::abs(At(builder_.spec_.pull, builder_.frame_.h)) < 0.5) {
        return Out::Failure("A mold base needs the cavity and core of a mold that opens along X, Y or Z");
    }
    builder_.frame_.u0 = 0.5 * (At(box.value.min, builder_.frame_.u) + At(box.value.max, builder_.frame_.u));
    builder_.frame_.v0 = 0.5 * (At(box.value.min, builder_.frame_.v) + At(box.value.max, builder_.frame_.v));
    auto low = Read(builder_.core_, builder_.frame_, -1.0);
    auto high = Read(builder_.cavity_, builder_.frame_, 1.0);
    if (!low || !high) {
        return Out::Failure(low ? high.error : low.error);
    }
    builder_.low_ = std::move(low.value);
    builder_.high_ = std::move(high.value);
    core_ = &builder_.low_.block;
    cavity_ = &builder_.high_.block;
    if (std::abs(core_->halfU - cavity_->halfU) > 0.01 || std::abs(core_->halfV - cavity_->halfV) > 0.01 ||
        std::abs(builder_.frame_.U(other.value.min) + builder_.frame_.U(other.value.max)) > 0.02 ||
        std::abs(builder_.frame_.V(other.value.min) + builder_.frame_.V(other.value.max)) > 0.02 ||
        cavity_->front < core_->front - 0.01) {
        return Out::Failure("The cavity and the core must belong to the same mold, the cavity on the side that it opens to");
    }
    if (std::min({builder_.spec_.clampPlate, builder_.spec_.supportPlate, builder_.spec_.retainerPlate,
                  builder_.spec_.ejectorPlate}) < 5.0 ||
        builder_.spec_.overhang < 0.0 || builder_.spec_.stroke < 0.0) {
        return Out::Failure("Each plate needs at least 5 mm");
    }
    if (const auto problem = builder_.ChooseSize(); !problem.empty()) {
        return Out::Failure(problem);
    }

    // Heights. The side of the core counts down from its back.
    standsOut_ = core_->farthest - core_->front;
    stroke_ = builder_.spec_.stroke > 0.0 ? builder_.spec_.stroke : std::ceil(standsOut_ + 5.0 - kSame);
    behind_ = builder_.spec_.supportPlate + stroke_ + builder_.spec_.retainerPlate;
    headHeight_ = builder_.rules_.returnPin.headHeight;
    if (const std::string problem = SizeStack(); !problem.empty()) {
        return Out::Failure(problem);
    }

    if (const std::string problem = PlaceGuides(); !problem.empty()) {
        return Out::Failure(problem);
    }

    back_ = &builder_.rules_.returnPin;
    backU_ = builder_.ReturnPinU();
    backV_ = builder_.halfL_ - 0.5 * kEnd;

    if (const std::string problem = PlaceScrews(); !problem.empty()) {
        return Out::Failure(problem);
    }

    if (const std::string problem = PlacePins(); !problem.empty()) {
        return Out::Failure(problem);
    }
    builder_.Drill(clampBottom_, 0.0, 0.0, bottom_, floor_, 30.0); // The rod of the machine that pushes

    if (const std::string problem = FinishPlates(); !problem.empty()) {
        return Out::Failure(problem);
    }
    std::ranges::move(builder_.base_.parts, std::back_inserter(parts_));
    builder_.base_.parts = std::move(parts_);
    return builder_.error_.empty() ? Out::Success(std::move(builder_.base_)) : Out::Failure(builder_.error_);
}

std::string MoldPlates::SizeStack() {
    if (!builder_.spec_.pins.empty()) {
        const double given = builder_.spec_.pins.front().behind;
        if (given < behind_ - kSame) {
            return "The ejector pins are too short for this mold base. Set their length behind the core to at least " +
                   std::to_string(std::lround(std::ceil(behind_ - kSame))) + " mm";
        }
        behind_ = given;
        stroke_ = behind_ - builder_.spec_.supportPlate - builder_.spec_.retainerPlate;
        for (const auto& pin : builder_.spec_.pins) {
            const auto size = std::ranges::find(kernel::kEjectorSizes, pin.diameter, &kernel::EjectorSize::diameter);
            if (size == kernel::kEjectorSizes.end()) {
                return "There is no ejector pin of this diameter";
            }
            headHeight_ = std::max(headHeight_, size->headHeight);
        }
    }
    if (builder_.spec_.retainerPlate < headHeight_ + 3.0) {
        return "The plate that holds the heads of the pins must be at least " + std::to_string(std::lround(headHeight_ + 3.0)) + " mm thick";
    }
    heads_ = core_->back - behind_; // Where the two ejector plates meet
    support_ = core_->back - builder_.spec_.supportPlate;
    floor_ = heads_ - builder_.spec_.ejectorPlate - kRest;
    bottom_ = floor_ - builder_.spec_.clampPlate;
    top_ = cavity_->back + builder_.spec_.clampPlate;
    thickA_ = cavity_->back - cavity_->front;
    thickB_ = core_->front - core_->back;
    strip_ = builder_.rules_.strip;
    halfEjector_ = builder_.EjectorHalf();
    builder_.base_.stroke = stroke_;
    builder_.base_.height = (top_ - cavity_->front) + (core_->front - bottom_);
    return {};
}

std::string MoldPlates::PlaceGuides() {
    clampTop_ = Plate{"Clamping plate, cavity side",
                      builder_.Box(builder_.halfW_ + builder_.spec_.overhang, builder_.halfL_, cavity_->back, top_),
                      {}};
    plateA_ = Plate{"Cavity plate", builder_.Box(builder_.halfW_, builder_.halfL_, cavity_->front, cavity_->back), {}};
    plateB_ = Plate{"Core plate", builder_.Box(builder_.halfW_, builder_.halfL_, core_->back, core_->front), {}};
    plateS_ = Plate{"Support plate", builder_.Box(builder_.halfW_, builder_.halfL_, support_, core_->back), {}};
    retainer_ = Plate{"Ejector retainer plate", builder_.Box(halfEjector_, builder_.halfL_, heads_, heads_ + builder_.spec_.retainerPlate), {}};
    ejector_ = Plate{"Ejector plate", builder_.Box(halfEjector_, builder_.halfL_, heads_ - builder_.spec_.ejectorPlate, heads_), {}};
    clampBottom_ = Plate{"Clamping plate, ejector side",
                         builder_.Box(builder_.halfW_ + builder_.spec_.overhang, builder_.halfL_, bottom_, floor_),
                         {}};
    const double spacer = strip_ - 3.0;
    for (std::size_t i = 0; i < 2; ++i) {
        const double side = i == 0 ? -1.0 : 1.0;
        spacers_[i] = {"Spacer block", builder_.Box(0.5 * spacer, builder_.halfL_, floor_, support_, side * (builder_.halfW_ - 0.5 * spacer)), {}};
    }
    if (!builder_.error_.empty()) {
        return builder_.error_;
    }
    for (Plate* plate : {&plateA_, &plateB_}) { // Pockets for the halves
        const double from = plate == &plateA_ ? cavity_->front : core_->back;
        const double to = plate == &plateA_ ? cavity_->back : core_->front;
        std::vector<Shape> pocket{builder_.Box(core_->halfU, core_->halfV, from - 1.0, to + 1.0)};
        for (const double u : {-1.0, 1.0}) {
            for (const double v : {-1.0, 1.0}) {
                pocket.push_back(builder_.Rod(u * (core_->halfU - 0.5 * kRelief), v * (core_->halfV - 0.5 * kRelief), from - 1.0,
                                              to + 1.0, 2.0 * kRelief));
            }
        }
        plate->shape = builder_.Cut(plate->shape, builder_.Join(pocket));
    }

    const double reach = std::max(0.8 * thickB_, standsOut_ + 10.0);
    if (reach > thickB_ + builder_.spec_.supportPlate) {
        return "The core stands out too far for the guides. Use a thicker support plate";
    }
    const double flange = builder_.rules_.pillar + 5.0;
    const double flangeHeight = std::min(6.0, 0.4 * thickA_);
    guideU_ = builder_.halfW_ - 0.5 * strip_;
    for (const auto& guide : builder_.Guides()) {
        const double gu = guide.u;
        const double gv = guide.v;
        builder_.Drill(plateA_, gu, gv, cavity_->back, cavity_->front, builder_.rules_.pillar, flange, flangeHeight);
        builder_.Drill(plateB_, gu, gv, core_->back, core_->front, builder_.rules_.bush, builder_.rules_.bush + 4.0, std::min(5.0, 0.4 * thickB_));
        const double below = std::max(0.0, reach - thickB_);
        builder_.Drill(plateS_, gu, gv, core_->back, core_->back - std::min(builder_.spec_.supportPlate, below + 3.0), builder_.rules_.pillar + 1.0);
        builder_.Add("Guide pillar " + std::to_string(std::lround(builder_.rules_.pillar)),
                     builder_.Join({builder_.Rod(gu, gv, cavity_->back, cavity_->front - reach, builder_.rules_.pillar),
                                    builder_.Rod(gu, gv, cavity_->back, cavity_->back - flangeHeight, flange)}));
        builder_.Add("Guide bush " + std::to_string(std::lround(builder_.rules_.pillar)),
                     builder_.Cut(builder_.Join({builder_.Rod(gu, gv, core_->back, core_->front, builder_.rules_.bush),
                                                 builder_.Rod(gu, gv, core_->back, core_->back + std::min(5.0, 0.4 * thickB_),
                                                              builder_.rules_.bush + 4.0)}),
                                  builder_.Rod(gu, gv, core_->back - 1.0, core_->front + 1.0, builder_.rules_.pillar)));
    }
    return {};
}

std::string MoldPlates::PlaceScrews() {
    // Ways in for the fittings of the cooling
    for (const bool isCore : {false, true}) {
        const Half& half = isCore ? builder_.low_ : builder_.high_;
        Plate& plate = isCore ? plateB_ : plateA_;
        for (const bool alongU : {true, false}) {
            for (const auto& bore : alongU ? half.sideU : half.sideV) {
                const double wide = bore.diameter + kFitting;
                const double side = (alongU ? bore.u : bore.v) > 0.0 ? 1.0 : -1.0;
                HoleSpec hole;
                hole.diameter = wide;
                hole.axis = alongU ? kernel::Axis3{builder_.frame_.Point(side * builder_.halfW_, bore.v, bore.h),
                                                   builder_.frame_.Way(-side, 0.0, 0.0)}
                                   : kernel::Axis3{builder_.frame_.Point(bore.u, side * builder_.halfL_, bore.h),
                                                   builder_.frame_.Way(0.0, -side, 0.0)};
                hole.depth = alongU ? builder_.halfW_ - core_->halfU + 0.01 : builder_.halfL_ - core_->halfV + 0.01;
                plate.holes.push_back(hole);
            }
        }
    }

    // Screws, from both ends
    const BoltSize& screw = builder_.rules_.screw;
    const double least = 1.25 * screw.diameter; // In the thread
    const double sink = std::min(screw.diameter + 1.0, builder_.spec_.clampPlate - 3.0);
    const double headWide = screw.socketDiameter + 2.0;
    if (sink < screw.diameter) {
        return "The clamping plates are too thin for the heads of the screws";
    }
    const double gripA = builder_.spec_.clampPlate - sink;
    const double gripB = builder_.spec_.clampPlate + (support_ - floor_) + builder_.spec_.supportPlate - sink;
    const double lengthA = StandardBoltLength(screw, gripA + least);
    const double lengthB = StandardBoltLength(screw, gripB + least);
    if (lengthA <= 0.0 || lengthB <= 0.0) {
        return "There is no standard screw that is long enough for this mold base";
    }
    if (lengthA - gripA > thickA_ - 2.0 || lengthB - gripB > thickB_ - 2.0) {
        return "The halves are too thin for the screws. They need about " + std::to_string(std::lround(least + 8.0)) +
               " mm from the parting line to the back";
    }
    for (const double u : {-1.0, 1.0}) {
        for (const double v : {-1.0, 1.0}) {
            const double su = u * guideU_;
            builder_.Drill(clampTop_, su, v * builder_.screwA_, top_, cavity_->back, screw.clearance, headWide, sink);
            builder_.Drill(plateA_, su, v * builder_.screwA_, cavity_->back,
                           cavity_->back - std::min(thickA_ - 1.0, lengthA - gripA + 4.0), TapDrill(screw));
            builder_.Screw(screw, su, v * builder_.screwA_, top_ - sink, -1.0, lengthA);
            builder_.Drill(clampBottom_, su, v * builder_.screwB_, bottom_, floor_, screw.clearance, headWide, sink);
            builder_.Drill(spacers_[u < 0.0 ? 0 : 1], su, v * builder_.screwB_, floor_, support_, screw.clearance);
            builder_.Drill(plateS_, su, v * builder_.screwB_, support_, core_->back, screw.clearance);
            builder_.Drill(plateB_, su, v * builder_.screwB_, core_->back,
                           core_->back + std::min(thickB_ - 1.0, lengthB - gripB + 4.0), TapDrill(screw));
            builder_.Screw(screw, su, v * builder_.screwB_, bottom_ + sink, 1.0, lengthB);
        }
    }
    return {};
}

std::string MoldPlates::PlacePins() {
    // What moves: the pins of the part, and the return pins that push everything back when the mold closes
    for (const auto& pin : builder_.spec_.pins) {
        const auto size = std::ranges::find(kernel::kEjectorSizes, pin.diameter, &kernel::EjectorSize::diameter);
        const double pu = builder_.frame_.U(pin.at);
        const double pv = builder_.frame_.V(pin.at);
        builder_.Drill(plateS_, pu, pv, core_->back, support_, pin.diameter + 1.0);
        builder_.Drill(retainer_, pu, pv, heads_, heads_ + builder_.spec_.retainerPlate, pin.diameter + 0.5,
                       size->headDiameter + 0.5, size->headHeight);
    }
    const BoltSize* join = FindBoltSize(builder_.base_.width < 300.0 ? 6.0 : 8.0);
    const double joinSink = join ? join->diameter + 0.5 : 0.0;
    const double joinGrip = builder_.spec_.ejectorPlate - joinSink;
    const double joinLength = join && joinGrip > 2.0 ? StandardBoltLength(*join, joinGrip + join->diameter) : 0.0;
    if (joinLength <= 0.0 || joinLength - joinGrip > builder_.spec_.retainerPlate - 1.0) {
        return "The two ejector plates are too thin for the screws that join them";
    }
    for (const double u : {-1.0, 1.0}) {
        for (const double v : {-1.0, 1.0}) {
            const double pu = u * backU_;
            const double pv = v * backV_;
            builder_.Drill(ejector_, 0.5 * pu, pv, heads_ - builder_.spec_.ejectorPlate, heads_, join->clearance,
                           join->socketDiameter + 1.0, joinSink);
            builder_.Drill(retainer_, 0.5 * pu, pv, heads_, heads_ + builder_.spec_.retainerPlate, TapDrill(*join));
            builder_.Screw(*join, 0.5 * pu, pv, heads_ - joinGrip, 1.0, joinLength);
            builder_.Drill(plateB_, pu, pv, core_->front, core_->back, back_->diameter);
            builder_.Drill(plateS_, pu, pv, core_->back, support_, back_->diameter + 1.0);
            builder_.Drill(retainer_, pu, pv, heads_, heads_ + builder_.spec_.retainerPlate, back_->diameter + 0.5,
                           back_->headDiameter + 0.5, back_->headHeight);
            builder_.Add("Return pin " + std::to_string(std::lround(back_->diameter)) + " x " +
                             std::to_string(std::lround(core_->front - heads_)),
                         builder_.Join({builder_.Rod(pu, pv, heads_, core_->front, back_->diameter),
                                        builder_.Rod(pu, pv, heads_, heads_ + back_->headHeight, back_->headDiameter)}));
        }
    }
    return {};
}

std::string MoldPlates::FinishPlates() {
    // The nozzle
    const Opening* sprue = nullptr;
    for (const auto& opening : builder_.high_.back) {
        sprue = !sprue || opening.diameter > sprue->diameter ? &opening : sprue;
    }
    if (sprue) {
        builder_.Drill(clampTop_, sprue->u, sprue->v, top_, cavity_->back, sprue->diameter);
    }
    if (builder_.spec_.locatingRing > 0.0) {
        const double hole = std::max(0.4 * builder_.spec_.locatingRing, sprue ? sprue->diameter + 10.0 : 0.0);
        if (hole > builder_.spec_.locatingRing - 10.0) {
            return "The locating ring is too small for the sprue";
        }
        const double u = sprue ? sprue->u : 0.0;
        const double v = sprue ? sprue->v : 0.0;
        builder_.Add("Locating ring " + std::to_string(std::lround(builder_.spec_.locatingRing)),
                     builder_.Cut(builder_.Rod(u, v, top_, top_ + 12.0, builder_.spec_.locatingRing),
                                  builder_.Rod(u, v, top_ - 1.0, top_ + 13.0, hole)));
    }

    for (Plate* plate : {&clampTop_, &plateA_, &plateB_, &plateS_, &spacers_[0], &spacers_[1], &retainer_, &ejector_, &clampBottom_}) {
        if (!builder_.error_.empty()) {
            return builder_.error_;
        }
        if (!plate->holes.empty()) {
            plate->shape = builder_.Keep(KernelAdapter::MakeHoles(plate->shape, plate->holes));
        }
        if (builder_.error_.empty() && KernelAdapter::Validate(plate->shape).solidCount != 1) {
            return "The holes would cut a plate apart: " + plate->name;
        }
        parts_.push_back({plate->name + builder_.SizeText(plate->shape), plate->shape});
    }
    return {};
}

Result<MoldBase> Builder::Build() {
    return MoldPlates(*this).Run();
}

} // namespace

const std::vector<MoldBaseSize>& MoldBaseSizes() {
    static const std::vector<MoldBaseSize> sizes{
        {156, 156}, {156, 196}, {156, 246}, {190, 246}, {196, 196}, {196, 246}, {196, 296}, {196, 346}, {216, 246}, {216, 296},
        {218, 246}, {218, 296}, {246, 246}, {246, 296}, {246, 346}, {246, 396}, {246, 446}, {296, 296}, {296, 346}, {296, 396},
        {296, 446}, {316, 346}, {316, 396}, {346, 346}, {346, 396}, {346, 446}, {346, 496}, {346, 546}, {396, 396}, {396, 446},
        {396, 496}, {396, 546}, {446, 446}, {446, 496}, {446, 546}, {446, 596}, {496, 496}, {496, 546}, {496, 596}, {546, 546}};
    return sizes;
}

Result<MoldBase> MakeMoldBase(const Shape& core, const Shape& cavity, const MoldBaseSpec& spec) {
    if (core.IsNull() || cavity.IsNull()) {
        return Result<MoldBase>::Failure("A mold base needs the cavity and the core of a mold");
    }
    return Builder(core, cavity, spec).Build();
}

} // namespace spark3d::generators
