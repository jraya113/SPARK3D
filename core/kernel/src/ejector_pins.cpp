// Ejector pins and their holes in the core of a mold.
#include "spark3d/kernel/ejector_pins.hpp"

#include "mold_parts.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <IntCurvesFace_ShapeIntersector.hxx>
#include <Standard_Failure.hxx>
#include <gp_Dir.hxx>
#include <gp_Lin.hxx>
#include <gp_Pnt.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <optional>
#include <string>

namespace spark3d::kernel {

namespace {

using namespace mold;

constexpr double kSame = 1.0e-3;
constexpr int kAround = 12; // Places on the rim of a pin that are looked at

/// Looks along the way the mold opens.
class Probe {
public:
    Probe(const Shape& shape, int axis, double sign)
        : axis_(axis), sign_(sign) {
        ray_.Load(OcctShape(shape), 1.0e-6);
        const auto bounds = KernelAdapter::ComputeBoundingBox(shape);
        box = bounds ? bounds.value : BoundingBox{};
        low = sign > 0.0 ? At(box.min, axis) : -At(box.max, axis);
        high = sign > 0.0 ? At(box.max, axis) : -At(box.min, axis);
    }

    /// Heights along the way at which a line through `at` goes in and out of the shape, from low to high.
    std::vector<double> Heights(const Vec3& at) {
        Vec3 from = at;
        At(from, axis_) = sign_ * (low - 1.0);
        Vec3 way{};
        At(way, axis_) = sign_;
        ray_.Perform(gp_Lin(gp_Pnt(from.x, from.y, from.z), gp_Dir(way.x, way.y, way.z)), 0.0, high - low + 2.0);
        std::vector<double> heights;
        for (int i = 1; ray_.IsDone() && i <= ray_.NbPnt(); ++i) {
            heights.push_back(low - 1.0 + ray_.WParameter(i));
        }
        std::sort(heights.begin(), heights.end());
        heights.erase(std::unique(heights.begin(), heights.end(), [](double a, double b) { return b - a < 1.0e-6; }), heights.end());
        return heights;
    }

    BoundingBox box{};
    double low = 0.0;
    double high = 0.0;

private:
    IntCurvesFace_ShapeIntersector ray_;
    int axis_;
    double sign_;
};

/// Points on a circle around `at`, across the axis.
std::vector<Vec3> Rim(const Vec3& at, int axis, double radius) {
    std::vector<Vec3> points;
    for (int i = 0; i < kAround; ++i) {
        const double angle = 2.0 * std::numbers::pi * i / kAround;
        Vec3 p = at;
        At(p, (axis + 1) % 3) += radius * std::cos(angle);
        At(p, (axis + 2) % 3) += radius * std::sin(angle);
        points.push_back(p);
    }
    return points;
}

double Across(const Vec3& a, const Vec3& b, int axis) {
    return std::hypot(At(a, (axis + 1) % 3) - At(b, (axis + 1) % 3), At(a, (axis + 2) % 3) - At(b, (axis + 2) % 3));
}

constexpr const char* kNoPlace =
    "The core has no level place that is large enough for these pins. Use thinner ones, or draw their places as points";

/// Where a part lies between the halves, seen along the way the mold opens.
struct Area {
    double minU = 0.0;
    double maxU = 0.0;
    double minV = 0.0;
    double maxV = 0.0;
    [[nodiscard]] double Wide() const { return maxU - minU; }
    [[nodiscard]] double Tall() const { return maxV - minV; }
};

/// Finds the parts between the halves, and the places on them that have room for a pin.
class Finder {
public:
    Finder(const Shape& core, const Shape& cavity, int axis, double sign, double diameter)
        : u((axis + 1) % 3), v((axis + 2) % 3), below_(core, axis, sign), above_(cavity, axis, sign), axis_(axis), diameter_(diameter) {}

    std::vector<Area> Areas() {
        const auto& box = below_.box;
        const double wide = At(box.max, u) - At(box.min, u);
        const double tall = At(box.max, v) - At(box.min, v);
        const double step = std::max(wide, tall) / 90.0;
        const int columns = std::max(1, static_cast<int>(wide / step));
        const int rows = std::max(1, static_cast<int>(tall / step));
        const auto point = [&](int column, int row) {
            Vec3 p{};
            At(p, u) = At(box.min, u) + (column + 0.5) * wide / columns;
            At(p, v) = At(box.min, v) + (row + 0.5) * tall / rows;
            return p;
        };
        const auto cell = [&](int column, int row) { return static_cast<std::size_t>(row * columns + column); };
        std::vector<double> gaps(static_cast<std::size_t>(columns * rows), -1.0);
        double closed = std::numeric_limits<double>::max(); // More than 0 when the halves are shown opened
        for (int row = 0; row < rows; ++row) {
            for (int column = 0; column < columns; ++column) {
                if (const auto gap = Gap(point(column, row))) {
                    gaps[cell(column, row)] = *gap;
                    closed = std::min(closed, *gap);
                }
            }
        }
        shut_ = closed + 0.05;
        std::vector<Area> areas;
        for (int start = 0; start < columns * rows; ++start) {
            if (gaps[static_cast<std::size_t>(start)] < shut_) {
                continue;
            }
            std::vector<std::array<int, 2>> open{{start % columns, start / columns}};
            gaps[static_cast<std::size_t>(start)] = -1.0;
            std::array<std::array<int, 2>, 4> ends{open[0], open[0], open[0], open[0]}; // Least and most, along u and v
            while (!open.empty()) {
                const auto here = open.back();
                open.pop_back();
                ends[0] = here[0] < ends[0][0] ? here : ends[0];
                ends[1] = here[0] > ends[1][0] ? here : ends[1];
                ends[2] = here[1] < ends[2][1] ? here : ends[2];
                ends[3] = here[1] > ends[3][1] ? here : ends[3];
                constexpr std::array<std::array<int, 2>, 4> kWays{{{1, 0}, {-1, 0}, {0, 1}, {0, -1}}};
                for (const auto& way : kWays) {
                    const int column = here[0] + way[0];
                    const int row = here[1] + way[1];
                    if (column >= 0 && row >= 0 && column < columns && row < rows && gaps[cell(column, row)] >= shut_) {
                        gaps[cell(column, row)] = -1.0;
                        open.push_back({column, row});
                    }
                }
            }
            const auto edge = [&](std::size_t end, int across, double way) {
                return Edge(point(ends[end][0], ends[end][1]), across, way * 1.5 * step);
            };
            areas.push_back({edge(0, u, -1.0), edge(1, u, 1.0), edge(2, v, -1.0), edge(3, v, 1.0)});
        }
        return areas;
    }

    std::vector<Vec3> Spots(const Area& area) {
        std::vector<Vec3> spots;
        const double step = std::max(area.Wide(), area.Tall()) / 48.0;
        const int columns = std::max(1, static_cast<int>(area.Wide() / step));
        const int rows = std::max(1, static_cast<int>(area.Tall() / step));
        for (int row = 0; row <= rows; ++row) {
            for (int column = 0; column <= columns; ++column) {
                Vec3 p{};
                At(p, u) = area.minU + area.Wide() * column / columns;
                At(p, v) = area.minV + area.Tall() * row / rows;
                if (Fits(p)) {
                    spots.push_back(p);
                }
            }
        }
        return spots;
    }

    /// Room for the pin and a little steel around it, all under a level surface of the part.
    bool Fits(const Vec3& at) {
        const auto gap = Gap(at);
        const auto here = below_.Heights(at);
        if (!gap || *gap < shut_ || here.size() != 2) {
            return false;
        }
        for (const double r : {0.5 * diameter_ + 1.5, 0.5 * diameter_}) {
            for (const auto& p : Rim(at, axis_, r)) {
                const auto steel = below_.Heights(p);
                if (steel.size() != 2 || std::abs(steel.back() - here.back()) > 0.1 * diameter_) {
                    return false;
                }
                if (const auto room = Gap(p); !room || *room < shut_) { // Beside the part
                    return false;
                }
            }
        }
        return true;
    }

    int u;
    int v;

private:
    /// Between the halves. Nothing outside of them.
    std::optional<double> Gap(const Vec3& at) {
        const auto steel = below_.Heights(at);
        const auto roof = above_.Heights(at);
        return steel.empty() || roof.empty() ? std::nullopt : std::optional<double>(roof.front() - steel.back());
    }
    /// Where the part ends, between `from` and a place that lies `reach` farther.
    double Edge(const Vec3& from, int across, double reach) {
        double in = 0.0;
        double out = 1.0;
        for (int i = 0; i < 24; ++i) {
            const double half = 0.5 * (in + out);
            Vec3 p = from;
            At(p, across) += half * reach;
            const auto gap = Gap(p);
            (gap && *gap >= shut_ ? in : out) = half;
        }
        return At(from, across) + in * reach;
    }

    Probe below_;
    Probe above_;
    int axis_;
    double diameter_;
    double shut_ = 0.0;
};

/// Up to `count` of the spots, as far apart from each other as they can be.
std::vector<Vec3> Spread(const std::vector<Vec3>& spots, int count, double least, int axis) {
    std::vector<Vec3> places;
    Vec3 middle{};
    for (const auto& spot : spots) {
        middle = Add(middle, spot, 1.0 / static_cast<double>(spots.size()));
    }
    while (static_cast<int>(places.size()) < count) {
        double best = std::numeric_limits<double>::lowest();
        const Vec3* next = nullptr;
        for (const auto& spot : spots) {
            double away = Across(spot, middle, axis);
            if (count == 1) {
                away = -away; // A single pin goes to the middle.
            } else if (!places.empty()) {
                away = std::numeric_limits<double>::max();
            }
            for (const auto& place : places) {
                away = std::min(away, Across(spot, place, axis));
            }
            if (away > best + 1.0e-6) {
                best = away;
                next = &spot;
            }
        }
        if (!next || (!places.empty() && best < least)) {
            break;
        }
        places.push_back(*next);
    }
    return places;
}

const EjectorSize* SizeOf(double diameter) {
    const auto it = std::find_if(kEjectorSizes.begin(), kEjectorSizes.end(), [&](const auto& size) { return std::abs(size.diameter - diameter) < 1.0e-6; });
    return it == kEjectorSizes.end() ? nullptr : &*it;
}

std::string Problem(const Shape& core, const EjectorSpec& spec) {
    if (core.IsNull() || AxisOf(spec.pull) < 0) {
        return "Ejector pins need a mold that opens along X, Y or Z";
    }
    return SizeOf(spec.diameter) ? std::string() : "There is no ejector pin of this diameter";
}

} // namespace

Result<std::vector<Vec3>> FindEjectorPlaces(const Shape& core, const Shape& cavity, const EjectorSpec& spec, int count) {
    using Out = Result<std::vector<Vec3>>;
    if (const auto problem = Problem(core, spec); !problem.empty()) {
        return Out::Failure(problem);
    }
    if (cavity.IsNull() || count < 1 || count > kMostEjectors) {
        return Out::Failure("There can be 1 to " + std::to_string(kMostEjectors) + " ejector pins");
    }
    try {
        const int axis = AxisOf(spec.pull);
        const double sign = At(spec.pull, axis) > 0.0 ? 1.0 : -1.0;
        Finder finder(core, cavity, axis, sign, spec.diameter);
        const auto areas = finder.Areas();
        if (areas.empty()) {
            return Out::Failure(kNoPlace);
        }
        const double least = SizeOf(spec.diameter)->headDiameter + 1.0;
        std::vector<Vec3> places;
        const bool alike = std::all_of(areas.begin(), areas.end(), [&](const Area& area) {
            return std::abs(area.Wide() - areas[0].Wide()) < 0.01 && std::abs(area.Tall() - areas[0].Tall()) < 0.01;
        });
        if (!alike) { // One part in several areas
            std::vector<Vec3> spots;
            for (const auto& area : areas) {
                const auto more = finder.Spots(area);
                spots.insert(spots.end(), more.begin(), more.end());
            }
            places = Spread(spots, count, least, axis);
        } else {
            // Each part gets the same pins, as far as the number allows.
            const auto parts = static_cast<int>(areas.size());
            std::vector<Vec3> first;
            for (int i = 0; i < parts; ++i) {
                const int share = count / parts + (i < count % parts ? 1 : 0);
                const Area& area = areas[static_cast<std::size_t>(i)];
                if (i > 0 && share == static_cast<int>(first.size())) {
                    std::vector<Vec3> copies;
                    for (Vec3 place : first) {
                        At(place, finder.u) += area.minU - areas[0].minU;
                        At(place, finder.v) += area.minV - areas[0].minV;
                        if (finder.Fits(place)) {
                            copies.push_back(place);
                        }
                    }
                    if (copies.size() == first.size()) {
                        places.insert(places.end(), copies.begin(), copies.end());
                        continue;
                    }
                }
                const auto own = Spread(finder.Spots(area), share, least, axis);
                if (i == 0) {
                    first = own;
                }
                places.insert(places.end(), own.begin(), own.end());
            }
        }
        if (places.empty()) {
            return Out::Failure(kNoPlace);
        }
        if (static_cast<int>(places.size()) < count) {
            return Out::Failure("There is only room for " + std::to_string(places.size()) + (places.size() == 1 ? " pin" : " pins"));
        }
        return Out::Success(std::move(places));
    } catch (const Standard_Failure&) {
        return Out::Failure("The places for the pins could not be found");
    }
}

Result<EjectorPins> MakeEjectorPins(const Shape& core, const EjectorSpec& spec) {
    using Out = Result<EjectorPins>;
    if (const auto problem = Problem(core, spec); !problem.empty()) {
        return Out::Failure(problem);
    }
    const EjectorSize size = *SizeOf(spec.diameter);
    if (spec.places.empty() || spec.places.size() > static_cast<std::size_t>(kMostEjectors)) {
        return Out::Failure(spec.places.empty() ? "Draw a point for each ejector pin" : "There can be up to " + std::to_string(kMostEjectors) + " ejector pins");
    }
    if (spec.behind < size.headHeight || !(spec.guide > 0.0) || spec.clearance < 0.0) {
        return Out::Failure("The pins have to stand out behind the core by at least the height of their head");
    }
    try {
        const int axis = AxisOf(spec.pull);
        const double sign = At(spec.pull, axis) > 0.0 ? 1.0 : -1.0;
        Vec3 up{};
        At(up, axis) = sign;
        Probe probe(core, axis, sign);
        const double radius = 0.5 * spec.diameter;
        EjectorPins result;
        for (std::size_t i = 0; i < spec.places.size(); ++i) {
            const std::string name = "Pin " + std::to_string(i + 1);
            const Vec3& place = spec.places[i];
            for (std::size_t k = 0; k < i; ++k) {
                if (Across(place, spec.places[k], axis) < size.headDiameter) {
                    return Out::Failure("Pins " + std::to_string(k + 1) + " and " + std::to_string(i + 1) + " are too close for their heads");
                }
            }
            double lowest = std::numeric_limits<double>::max();
            auto around = Rim(place, axis, radius + 0.5 * spec.clearance);
            around.push_back(place);
            for (const auto& p : around) {
                const auto steel = probe.Heights(p);
                if (steel.size() < 2) {
                    return Out::Failure(name + " is not on the core");
                }
                if (steel.size() > 2) {
                    return Out::Failure(name + " meets a cooling bore or another hole in the core");
                }
                lowest = std::min(lowest, steel.back());
            }
            const auto at = [&](double height) {
                Vec3 p = place;
                At(p, axis) = sign * height;
                return p;
            };
            // The core itself gives the end of the pin its shape.
            const double back = probe.low;
            const auto bar = KernelAdapter::MakeCylinder(radius, probe.high - back + 2.0, {at(back - 1.0), up});
            const auto inCore = bar ? KernelAdapter::Boolean(core, bar.value, BooleanOp::Common) : bar;
            const auto shank = KernelAdapter::MakeCylinder(radius, spec.behind, {at(back - spec.behind), up});
            const auto head = KernelAdapter::MakeCylinder(0.5 * size.headDiameter, size.headHeight, {at(back - spec.behind), up});
            if (!inCore || !shank || !head || KernelAdapter::Validate(inCore.value).solidCount != 1) {
                return Out::Failure(name + " could not be made");
            }
            const auto pin = UniteSolids({inCore.value, shank.value, head.value});
            const auto bounds = pin ? KernelAdapter::ComputeBoundingBox(pin.value) : Result<BoundingBox>::Failure(pin.error);
            if (!bounds || KernelAdapter::Validate(pin.value).solidCount != 1) {
                return Out::Failure(name + " could not be made");
            }
            result.pins.push_back(pin.value);
            result.lengths.push_back(At(bounds.value.max, axis) - At(bounds.value.min, axis));

            HoleSpec hole;
            hole.axis = {at(back), up};
            hole.diameter = spec.diameter;
            hole.throughAll = true;
            result.holes.push_back(hole);
            if (const double wider = lowest - back - spec.guide; wider > kSame && spec.clearance > 0.0) {
                hole.throughAll = false;
                hole.diameter = spec.diameter + spec.clearance;
                hole.depth = wider;
                result.holes.push_back(hole);
            }
        }
        return Out::Success(std::move(result));
    } catch (const Standard_Failure&) {
        return Out::Failure("The ejector pins could not be made");
    }
}

} // namespace spark3d::kernel
