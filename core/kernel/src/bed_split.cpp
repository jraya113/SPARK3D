#include "spark3d/kernel/print_parts.hpp"

#include "print_shapes.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/print_features.hpp"

#include <BRepAlgoAPI_Common.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace spark3d::kernel {

namespace {

using print::Place;
using print::Span;
using Pieces = Result<BedPieces>;

/// The model with cuts at even distances. Lists go by axis: X, Y and Z.
struct Grid {
    std::array<double, 3> low{};
    std::array<double, 3> size{};
    std::array<int, 3> count{1, 1, 1};

    [[nodiscard]] double Cut(std::size_t axis, int i) const {
        return low[axis] + size[axis] * i / count[axis];
    }
    /// One part along an axis. The outer ones reach a little out of the body.
    [[nodiscard]] Span Part(std::size_t axis, int i) const {
        return {Cut(axis, i) - (i == 0 ? 1.0 : 0.0), Cut(axis, i + 1) + (i + 1 == count[axis] ? 1.0 : 0.0)};
    }
    [[nodiscard]] double Total() const { return static_cast<double>(count[0]) * count[1] * count[2]; }
};

Grid GridOf(const BoundingBox& box, const BedSplitSpec& s) {
    Grid grid;
    grid.low = {box.min.x, box.min.y, box.min.z};
    grid.size = {box.SizeX(), box.SizeY(), box.SizeZ()};
    const auto parts = [&](std::size_t axis, double room) {
        return static_cast<int>(std::min(1.0e4, std::max(1.0, std::ceil(grid.size[axis] / room - 1.0e-6))));
    };
    const auto up = static_cast<std::size_t>(s.up);
    const std::size_t a = up == 0 ? 1 : 0, b = up == 2 ? 1 : 2;
    grid.count[up] = parts(up, s.height);
    // The body can also lie the other way round in the printer.
    const std::array straight{parts(a, s.bedX), parts(b, s.bedY)}, turned{parts(a, s.bedY), parts(b, s.bedX)};
    const auto& best = static_cast<double>(turned[0]) * turned[1] < static_cast<double>(straight[0]) * straight[1] ? turned : straight;
    grid.count[a] = best[0];
    grid.count[b] = best[1];
    return grid;
}

/// One side of a cell of the grid: a place in a cut, with Z across it.
struct CutPart {
    Place place;
    Span u;
    Span v;
};
std::vector<CutPart> CutPartsOf(const Grid& grid) {
    std::vector<CutPart> out;
    for (std::size_t axis = 0; axis < 3; ++axis) {
        const std::size_t a = (axis + 1) % 3, b = (axis + 2) % 3;
        for (int i = 1; i < grid.count[axis]; ++i) {
            for (int j = 0; j < grid.count[a]; ++j) {
                for (int k = 0; k < grid.count[b]; ++k) {
                    std::array<double, 3> at{}, along{}, out3{};
                    at[axis] = grid.Cut(axis, i);
                    along[a] = 1.0;
                    out3[axis] = 1.0;
                    out.push_back({{gp_Pnt(at[0], at[1], at[2]), gp_Dir(along[0], along[1], along[2]), gp_Dir(out3[0], out3[1], out3[2])},
                                   grid.Part(a, j), grid.Part(b, k)});
                }
            }
        }
    }
    return out;
}

/// Finds places for pins, and remembers where the body is still solid.
class PinPlaces {
public:
    PinPlaces(const Shape& body, const BedSplitSpec& spec) : free_(body), spec_(spec) {}

    /// Up to two pins for each area of the cut.
    [[nodiscard]] int Add(const CutPart& cut) {
        BRepBuilderAPI_MakePolygon outline;
        outline.Add(cut.place.Point(cut.u.from, cut.v.from));
        outline.Add(cut.place.Point(cut.u.to, cut.v.from));
        outline.Add(cut.place.Point(cut.u.to, cut.v.to));
        outline.Add(cut.place.Point(cut.u.from, cut.v.to));
        outline.Close();
        BRepAlgoAPI_Common common(BRepBuilderAPI_MakeFace(outline.Wire(), true).Face(), UnwrapShape(free_));
        const ShapeMap areas = common.IsDone() ? SubShapes(common.Shape(), TopAbs_FACE) : ShapeMap{};
        int bare = 0;
        for (int i = 1; i <= areas.Extent(); ++i) {
            bare += AddTo(areas.FindKey(i), cut.place) ? 0 : 1;
        }
        return bare;
    }
    [[nodiscard]] const std::vector<Place>& Places() const { return places_; }

private:
    bool AddTo(const TopoDS_Shape& area, const Place& place) {
        constexpr double kWall = 2.0;
        const print::FlatBorder border(area, place);
        auto spots = SpotsIn(border, 0.5 * spec_.pin + spec_.clearance + kWall);
        int added = 0;
        for (int attempt = 0; attempt < 8 && added < 2 && !spots.empty(); ++attempt) {
            // The first pin goes to one end of the longest distance, and the second one as far from it as possible.
            const auto next = added == 0 ? Farthest(spots) : FarthestFrom(spots, lastSpot_);
            const Vec2 spot = spots[next];
            if (added == 1 && std::hypot(spot.u - lastSpot_.u, spot.v - lastSpot_.v) < 2.0 * (spec_.pin + kWall)) {
                break;
            }
            spots.erase(spots.begin() + static_cast<std::ptrdiff_t>(next));
            if (Take({place.Point(spot.u, spot.v), place.x, place.z})) {
                lastSpot_ = spot;
                ++added;
            }
        }
        return added > 0;
    }

    [[nodiscard]] static std::vector<Vec2> SpotsIn(const print::FlatBorder& border, double free) {
        constexpr int kSteps = 24;
        std::vector<Vec2> out;
        const Vec2 low{border.Min().u + free, border.Min().v + free}, high{border.Max().u - free, border.Max().v - free};
        if (low.u > high.u + kNear || low.v > high.v + kNear) {
            return out;
        }
        for (int i = 0; i <= kSteps; ++i) {
            for (int j = 0; j <= kSteps; ++j) {
                const Vec2 p{low.u + (high.u - low.u) * i / kSteps, low.v + (high.v - low.v) * j / kSteps};
                if (border.Contains(p) && border.DistanceTo(p) >= free - kNear) {
                    out.push_back(p);
                }
            }
        }
        return out;
    }
    static std::size_t FarthestFrom(const std::vector<Vec2>& spots, const Vec2& from) {
        const auto far = std::ranges::max_element(spots, {}, [&](const Vec2& p) { return std::hypot(p.u - from.u, p.v - from.v); });
        return static_cast<std::size_t>(far - spots.begin());
    }
    static std::size_t Farthest(const std::vector<Vec2>& spots) {
        std::size_t best = 0;
        double most = -1.0;
        for (std::size_t i = 0; i < spots.size(); ++i) {
            const Vec2& other = spots[FarthestFrom(spots, spots[i])];
            const double distance = std::hypot(other.u - spots[i].u, other.v - spots[i].v);
            if (distance > most + kNear) {
                most = distance;
                best = i;
            }
        }
        return best;
    }

    /// Fails where the hole would come out of the body or into another hole.
    bool Take(const Place& place) {
        const double radius = 0.5 * spec_.pin + spec_.clearance + kLeastPrintedWall, reach = spec_.pinDepth + kLeastPrintedWall;
        const Shape room = WrapShape(print::Rod(place, radius, {-reach, reach}));
        const auto inside = KernelAdapter::Boolean(free_, room, BooleanOp::Common);
        if (!inside || print::VolumeOf(inside.value) < print::VolumeOf(room) * (1.0 - 1.0e-6)) {
            return false;
        }
        const auto left = KernelAdapter::Boolean(free_, room, BooleanOp::Cut);
        if (!left) {
            return false;
        }
        free_ = left.value;
        places_.push_back(place);
        return true;
    }

    Shape free_;
    const BedSplitSpec& spec_;
    std::vector<Place> places_;
    Vec2 lastSpot_{};
};

std::string ProblemOf(const BedSplitSpec& s) {
    if (std::min({s.bedX, s.bedY, s.height}) < 10.0) {
        return "The room of the printer must be at least 10 mm in each direction";
    }
    if (s.up < 0 || s.up > 2) {
        return "Unknown direction";
    }
    if (s.pin < 0.0 || s.clearance < 0.0 || (s.pin > 0.0 && s.pinDepth < 1.0)) {
        return "The pins need a diameter above 0 and a depth of at least 1 mm";
    }
    return {};
}

/// Cuts the body along the grid. Loose pieces of one cell are pieces of their own.
Result<bool> CutCells(const Shape& body, const Grid& grid, const std::optional<TopologyHistory>& before, BedPieces& out) {
    using Cut = Result<bool>;
    const Place world{gp::Origin(), gp::DX(), gp::DZ()};
    for (int k = 0; k < grid.count[2]; ++k) {
        for (int j = 0; j < grid.count[1]; ++j) {
            for (int i = 0; i < grid.count[0]; ++i) {
                const Shape cell = WrapShape(print::Block(world, grid.Part(0, i), grid.Part(1, j), grid.Part(2, k)));
                TopologyHistory step;
                const auto part = KernelAdapter::Boolean(body, cell, BooleanOp::Common, &step);
                const auto solids = part ? SolidsIn(part.value) : std::vector<Shape>{};
                if (solids.size() == 1 && out.pieces.empty()) {
                    out.history = before ? JoinHistories(*before, step) : step;
                    out.pieces.push_back(part.value);
                    continue;
                }
                out.pieces.insert(out.pieces.end(), solids.begin(), solids.end());
            }
        }
    }
    double sum = 0.0;
    for (const auto& piece : out.pieces) {
        sum += print::VolumeOf(piece);
    }
    const double all = print::VolumeOf(body);
    return out.pieces.size() < 2 || std::abs(sum - all) > 1.0e-4 * all ? Cut::Failure("The body could not be cut into pieces") : Cut::Success(true);
}

} // namespace

Result<BedPieces> SplitForBed(const Shape& body, const BedSplitSpec& s) {
    if (const auto problem = ProblemOf(s); !problem.empty()) {
        return Pieces::Failure(problem);
    }
    const auto box = KernelAdapter::ComputeBoundingBox(body);
    if (!box) {
        return Pieces::Failure(box.error);
    }
    const Grid grid = GridOf(box.value, s);
    if (grid.Total() < 2.0) {
        return Pieces::Failure("The body already fits this printer");
    }
    if (grid.Total() > kMostBedPieces) {
        return Pieces::Failure("The body would be cut into more than " + std::to_string(kMostBedPieces) + " pieces");
    }
    return Guarded("The body could not be cut into pieces", [&]() {
        BedPieces out;
        Shape drilled = body;
        std::optional<TopologyHistory> history;
        if (s.pin > 0.0) {
            PinPlaces places(body, s);
            for (const auto& cut : CutPartsOf(grid)) {
                out.cutsWithoutPins += places.Add(cut);
            }
            std::vector<TopoDS_Shape> holes;
            for (const auto& place : places.Places()) {
                holes.push_back(print::Rod(place, 0.5 * s.pin + s.clearance, {-s.pinDepth, s.pinDepth}));
                const double half = s.pinDepth - std::max(s.clearance, 0.2); // Glue and dust need some room.
                out.pins.push_back(WrapShape(print::Rod(place, 0.5 * s.pin, {-half, half})));
            }
            if (!holes.empty()) {
                const auto tool = print::Together(holes);
                TopologyHistory step;
                const auto cut = tool ? KernelAdapter::Boolean(body, tool.value, BooleanOp::Cut, &step) : tool;
                if (!cut) {
                    return Pieces::Failure(cut.error);
                }
                drilled = cut.value;
                history = std::move(step);
            }
        }
        const auto cells = CutCells(drilled, grid, history, out);
        return cells ? Pieces::Success(std::move(out)) : Pieces::Failure(cells.error);
    });
}

} // namespace spark3d::kernel
