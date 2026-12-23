// Bores for cooling water through the pieces of a mold.
#include "spark3d/kernel/mold_cooling.hpp"

#include "mold_parts.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <Standard_Failure.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Pnt.hxx>

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>

namespace spark3d::kernel {

namespace {

using namespace mold;

constexpr double kSame = 1.0e-3;

std::string Text(double value) {
    const long tenths = std::lround(std::ceil(value * 10.0 - 1.0e-6));
    return std::to_string(tenths / 10) + (tenths % 10 == 0 ? "" : "." + std::to_string(tenths % 10));
}

/// The faces of a piece, by what a bore has to do with them.
struct Faces {
    BoundingBox block{};
    std::vector<Shape> part;  // Those that shape the part, and the parting face
    std::vector<Shape> holes; // Through to the back, such as those of the sprue and of ejector pins
    double deepest = 0.0;     // How far the first ones reach to the back
    BoundingBox shaped{};     // Around those of them that stay clear of the sides of the block
    bool hasShaped = false;
};

Result<Faces> Sort(const Shape& piece, int axis, double sign) {
    using Out = Result<Faces>;
    const auto block = KernelAdapter::ComputeBoundingBox(piece);
    if (!block) {
        return Out::Failure(block.error);
    }
    Faces faces;
    faces.block = block.value;
    const double back = sign > 0.0 ? At(block.value.min, axis) : At(block.value.max, axis);
    faces.deepest = sign > 0.0 ? At(block.value.max, axis) : At(block.value.min, axis);
    for (const auto& info : KernelAdapter::EnumerateFaces(piece)) {
        const auto face = KernelAdapter::GetFaceSubShape(piece, info.index);
        const auto bounds = face ? KernelAdapter::ComputeBoundingBox(face.value) : Result<BoundingBox>::Failure(face.error);
        if (!bounds) {
            return Out::Failure(bounds.error);
        }
        const double first = sign > 0.0 ? At(bounds.value.min, axis) : At(bounds.value.max, axis);
        const double last = sign > 0.0 ? At(bounds.value.max, axis) : At(bounds.value.min, axis);
        bool onSide = false;  // Lies in a side of the block
        bool atSide = false;
        for (int other = 0; other < 3; ++other) {
            if (other == axis) {
                continue;
            }
            const double low = At(bounds.value.min, other) - At(block.value.min, other);
            const double high = At(block.value.max, other) - At(bounds.value.max, other);
            const bool flat = At(bounds.value.max, other) - At(bounds.value.min, other) < kSame;
            onSide = onSide || (flat && std::min(low, high) < kSame);
            atSide = atSide || std::min(low, high) < kSame;
        }
        if (std::abs(first - back) < kSame) {
            if (!onSide && std::abs(last - back) > kSame) {
                faces.holes.push_back(face.value);
            }
            continue;
        }
        if (onSide) {
            continue;
        }
        faces.part.push_back(face.value);
        faces.deepest = sign > 0.0 ? std::min(faces.deepest, first) : std::max(faces.deepest, first);
        if (!atSide) {
            for (int other = 0; other < 3; ++other) {
                At(faces.shaped.min, other) = faces.hasShaped ? std::min(At(faces.shaped.min, other), At(bounds.value.min, other)) : At(bounds.value.min, other);
                At(faces.shaped.max, other) = faces.hasShaped ? std::max(At(faces.shaped.max, other), At(bounds.value.max, other)) : At(bounds.value.max, other);
            }
            faces.hasShaped = true;
        }
    }
    return Out::Success(std::move(faces));
}

double DistanceTo(const Shape& faces, const Vec3& from, const Vec3& to) {
    if (faces.IsNull()) {
        return std::numeric_limits<double>::max();
    }
    BRepExtrema_DistShapeShape distance(OcctShape(faces), BRepBuilderAPI_MakeEdge(gp_Pnt(from.x, from.y, from.z), gp_Pnt(to.x, to.y, to.z)).Edge());
    return distance.IsDone() ? distance.Value() : 0.0;
}

double Between(const CoolingBore& a, const CoolingBore& b) {
    const auto edge = [](const CoolingBore& bore) {
        return BRepBuilderAPI_MakeEdge(gp_Pnt(bore.from.x, bore.from.y, bore.from.z), gp_Pnt(bore.to.x, bore.to.y, bore.to.z)).Edge();
    };
    BRepExtrema_DistShapeShape distance(edge(a), edge(b));
    return distance.IsDone() ? distance.Value() : 0.0;
}

Shape Together(const std::vector<Shape>& faces) {
    const auto all = faces.empty() ? Result<Shape>{} : MakeCompound(faces);
    return all ? all.value : Shape{};
}

Result<std::vector<CoolingBore>> Straight(const Faces& faces, const CoolingSpec& spec, int axis, double sign) {
    using Out = Result<std::vector<CoolingBore>>;
    const int along = AxisOf(spec.along);
    if (along < 0 || along == axis) {
        return Out::Failure("The bores have to run across the way the mold opens");
    }
    if (spec.count < 1 || spec.count > kMostBores) {
        return Out::Failure("There can be 1 to " + std::to_string(kMostBores) + " bores");
    }
    const int across = 3 - axis - along;
    const double radius = 0.5 * std::max(spec.diameter, spec.fittingDiameter);
    const double level = faces.deepest - sign * (spec.wall + 0.5 * spec.diameter);
    const double back = sign > 0.0 ? At(faces.block.min, axis) : At(faces.block.max, axis);
    constexpr double kLeastWall = 3.0; // To the outside of the block and to holes
    if (const double room = sign * (level - back) - radius; room < kLeastWall) {
        return Out::Failure("The bores need " + Text(kLeastWall - room) + " mm more steel behind the part. Make the block larger, the bores thinner or their distance smaller");
    }
    double low = faces.hasShaped ? At(faces.shaped.min, across) : 0.0;
    double high = faces.hasShaped ? At(faces.shaped.max, across) : 0.0;
    if (high - low < kSame) { // The part lies in the other half.
        const double width = At(faces.block.max, across) - At(faces.block.min, across);
        low = At(faces.block.min, across) + 0.2 * width;
        high = At(faces.block.max, across) - 0.2 * width;
    }
    const double step = (high - low) / spec.count;
    if (spec.count > 1 && step < 2.0 * radius + kLeastWall) {
        return Out::Failure("There is no room for that many bores");
    }
    const Shape holes = Together(faces.holes);
    std::vector<CoolingBore> bores;
    for (int i = 0; i < spec.count; ++i) {
        CoolingBore bore;
        bore.through = true;
        At(bore.from, axis) = At(bore.to, axis) = level;
        At(bore.from, along) = At(faces.block.min, along);
        At(bore.to, along) = At(faces.block.max, along);
        const double middle = low + (i + 0.5) * step;
        bool found = false;
        for (double aside = 0.0; aside <= 0.5 * step && !found; aside += 0.5) {
            for (const double at : {middle + aside, middle - aside}) {
                At(bore.from, across) = At(bore.to, across) = at;
                const bool inside = at - radius - kLeastWall > At(faces.block.min, across) && at + radius + kLeastWall < At(faces.block.max, across);
                const bool apart = bores.empty() || at - At(bores.back().from, across) >= 2.0 * radius + kLeastWall;
                if (inside && apart && DistanceTo(holes, bore.from, bore.to) >= 0.5 * spec.diameter + kLeastWall) {
                    found = true;
                    break;
                }
            }
        }
        if (!found) {
            return Out::Failure("Bore " + std::to_string(i + 1) + " finds no way past the sprue or the ejector pins. Use another number of bores or the other direction");
        }
        bores.push_back(bore);
    }
    return Out::Success(std::move(bores));
}

Result<std::vector<CoolingBore>> Drawn(const Faces& faces, const CoolingSpec& spec) {
    using Out = Result<std::vector<CoolingBore>>;
    if (spec.lines.size() > static_cast<std::size_t>(kMostBores)) {
        return Out::Failure("There can be up to " + std::to_string(kMostBores) + " bores");
    }
    const auto outside = [&](const Vec3& p) {
        for (int axis = 0; axis < 3; ++axis) {
            if (At(p, axis) < At(faces.block.min, axis) + kSame || At(p, axis) > At(faces.block.max, axis) - kSame) {
                return true;
            }
        }
        return false;
    };
    /// Where the line from inside the block leaves it
    const auto edge = [&](const Vec3& inside, const Vec3& out) {
        double part = 1.0;
        for (int axis = 0; axis < 3; ++axis) {
            const double way = At(out, axis) - At(inside, axis);
            const double limit = way > 0.0 ? At(faces.block.max, axis) : At(faces.block.min, axis);
            if (std::abs(way) > 1.0e-12) {
                part = std::min(part, (limit - At(inside, axis)) / way);
            }
        }
        return Add(inside, Add(out, inside, -1.0), std::max(0.0, part));
    };
    const Shape part = Together(faces.part);
    const Shape holes = Together(faces.holes);
    std::vector<CoolingBore> bores;
    for (std::size_t i = 0; i < spec.lines.size(); ++i) {
        const std::string name = "Bore " + std::to_string(i + 1);
        auto [from, to] = spec.lines[i];
        if (Distance(from, to) < kSame) {
            return Out::Failure(name + " has no length");
        }
        const Vec3 middle = Add({}, Add(from, to), 0.5);
        if (outside(middle)) {
            return Out::Failure(name + " runs beside the piece of the mold. Draw it inside");
        }
        if (!outside(from)) {
            std::swap(from, to);
        }
        if (!outside(from)) {
            return Out::Failure(name + " doesn't reach the outside, so it can't be drilled. Draw its line to a side of the block");
        }
        CoolingBore bore;
        bore.through = outside(to);
        bore.from = edge(middle, from);
        bore.to = bore.through ? edge(middle, to) : to;
        if (const double steel = DistanceTo(part, bore.from, bore.to) - 0.5 * spec.diameter; steel < spec.wall - kSame) {
            return Out::Failure(name + (steel <= 0.0 ? " runs into the part" : " leaves only " + Text(steel - 0.05) + " mm of steel to the part"));
        }
        if (DistanceTo(holes, bore.from, bore.to) < 0.5 * spec.diameter + kSame) {
            return Out::Failure(name + " meets the sprue or the hole of a pin");
        }
        bores.push_back(bore);
    }
    // Bores of one circuit cross or end at each other. Others need steel between them.
    for (std::size_t i = 0; i < bores.size(); ++i) {
        for (std::size_t k = 0; k < i; ++k) {
            const double between = Between(bores[i], bores[k]);
            if (between > 0.25 * spec.diameter && between < spec.diameter + 1.0) {
                return Out::Failure("Bores " + std::to_string(k + 1) + " and " + std::to_string(i + 1) + " nearly touch. Let them cross, or keep them apart");
            }
        }
    }
    return Out::Success(std::move(bores));
}

} // namespace

Result<std::vector<CoolingBore>> PlanCooling(const Shape& piece, const CoolingSpec& spec) {
    using Out = Result<std::vector<CoolingBore>>;
    const int axis = AxisOf(spec.pull);
    if (piece.IsNull() || axis < 0) {
        return Out::Failure("Cooling needs a mold that opens along X, Y or Z");
    }
    if (!(spec.diameter > 0.0) || !(spec.wall > 0.0)) {
        return Out::Failure("The diameter of the bores and their distance to the part must be larger than zero");
    }
    if (spec.fittingDiameter > 0.0 && (spec.fittingDiameter <= spec.diameter || !(spec.fittingDepth > 0.0))) {
        return Out::Failure("The bores are too wide for these fittings");
    }
    try {
        const double sign = At(spec.pull, axis) > 0.0 ? 1.0 : -1.0;
        const auto faces = Sort(piece, axis, sign);
        if (!faces) {
            return Out::Failure(faces.error);
        }
        return spec.lines.empty() ? Straight(faces.value, spec, axis, sign) : Drawn(faces.value, spec);
    } catch (const Standard_Failure&) {
        return Out::Failure("The bores could not be placed");
    }
}

std::vector<HoleSpec> CoolingHoles(const std::vector<CoolingBore>& bores, const CoolingSpec& spec) {
    std::vector<HoleSpec> holes;
    for (const auto& bore : bores) {
        const double length = Distance(bore.from, bore.to);
        const Vec3 along = Add({}, Add(bore.to, bore.from, -1.0), 1.0 / length);
        HoleSpec hole;
        hole.axis = {bore.from, along};
        hole.diameter = spec.diameter;
        hole.depth = length;
        hole.throughAll = bore.through;
        holes.push_back(hole);
        if (spec.fittingDiameter > spec.diameter) {
            hole.throughAll = false;
            hole.diameter = spec.fittingDiameter;
            hole.depth = std::min(spec.fittingDepth, 0.5 * length);
            holes.push_back(hole);
            if (bore.through) {
                hole.axis = {bore.to, Add({}, along, -1.0)};
                holes.push_back(hole);
            }
        }
    }
    return holes;
}

} // namespace spark3d::kernel
