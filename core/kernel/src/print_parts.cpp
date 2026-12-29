#include "spark3d/kernel/print_parts.hpp"

#include "print_shapes.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/print_features.hpp"

#include <TopLoc_Location.hxx>
#include <gp_Trsf.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <string>
#include <string_view>

namespace spark3d::kernel {

namespace {

using print::Block;
using print::Out;
using print::Place;
using print::Rod;

/// What one half of a hinge is made of.
struct Half {
    std::vector<TopoDS_Shape> parts;
    std::vector<TopoDS_Shape> gaps; // Cut from the leaf before the parts join it
};

Out Joined(const Half& half, const TopoDS_Shape& leaf) {
    const auto gaps = print::United(half.gaps);
    const auto cut = gaps ? KernelAdapter::Boolean(WrapShape(leaf), gaps.value, BooleanOp::Cut) : gaps;
    if (!cut) {
        return cut;
    }
    auto parts = half.parts;
    parts.push_back(UnwrapShape(cut.value));
    const auto made = print::United(parts);
    return made && SubShapes(UnwrapShape(made.value), TopAbs_SOLID).Extent() != 1
               ? Out::Failure("These sizes leave loose pieces. Make the leaves or the knuckles larger")
               : made;
}

// --- Labels ---

/// Digits like those of a calculator, 1 high, on a line with their left edge at 0. Rows are the three
/// bars across from the bottom, and then the four uprights: left and right below, left and right above.
constexpr std::array<std::string_view, 10> kDigits{"1011111", "0000101", "1111001", "1110101", "0100111",
                                                   "1110110", "1111110", "0010101", "1111111", "1110111"};
constexpr double kWide = 0.55;
constexpr double kStroke = 0.2;

std::vector<TopoDS_Shape> StrokesOf(char sign, double scale, double depth) {
    const Place place{gp::Origin(), gp::DX(), gp::DZ()};
    std::vector<TopoDS_Shape> out;
    const auto bar = [&](double x0, double x1, double y0, double y1) {
        out.push_back(Block(place, {x0 * scale, x1 * scale}, {y0 * scale, y1 * scale}, {-depth, 0.0}));
    };
    const double middle = 0.5 * (1.0 - kStroke);
    if (sign == '-' || sign == '+') {
        bar(0.0, kWide, middle, middle + kStroke);
        if (sign == '+') {
            const double x = 0.5 * (kWide - kStroke);
            bar(x, x + kStroke, 0.5 * (1.0 - kWide), 0.5 * (1.0 + kWide));
        }
    } else if (sign == '.') {
        bar(0.0, kStroke, 0.0, kStroke);
    } else {
        const auto lit = kDigits[static_cast<std::size_t>(sign - '0')];
        for (int i = 0; i < 3; ++i) {
            if (lit[static_cast<std::size_t>(i)] == '1') {
                bar(0.0, kWide, i * middle, i * middle + kStroke);
            }
        }
        for (int i = 0; i < 4; ++i) {
            if (lit[static_cast<std::size_t>(i) + 3] == '1') {
                const double x = (i & 1) != 0 ? kWide - kStroke : 0.0, y = i < 2 ? 0.0 : middle;
                bar(x, x + kStroke, y, y + middle + kStroke);
            }
        }
    }
    return out;
}

double WidthOf(std::string_view text) {
    double width = 0.0;
    for (const char sign : text) {
        width += (sign == '.' ? kStroke : kWide) + kStroke;
    }
    return width - kStroke;
}

/// Text that is cut into the plane z = `top`, around x = `middle`.
class Labels {
public:
    explicit Labels(double depth) : depth_(depth) {}

    void Add(std::string_view text, double middle, double bottom, double top, double height, double room) {
        const double scale = std::min(height, room / WidthOf(text));
        double x = middle - 0.5 * WidthOf(text) * scale;
        for (const char sign : text) {
            gp_Trsf move;
            move.SetTranslation({x, bottom, top});
            solids_.push_back(SignOf(sign, scale).Moved(TopLoc_Location(move)));
            x += ((sign == '.' ? kStroke : kWide) + kStroke) * scale;
        }
    }
    [[nodiscard]] const std::vector<TopoDS_Shape>& Solids() const { return solids_; }

private:
    TopoDS_Shape SignOf(char sign, double scale) {
        auto& known = known_[{sign, scale}];
        if (known.IsNull()) {
            const auto made = print::United(StrokesOf(sign, scale, depth_));
            if (!made) {
                throw Standard_Failure(made.error.c_str());
            }
            known = UnwrapShape(made.value);
        }
        return known;
    }

    double depth_;
    std::map<std::pair<char, double>, TopoDS_Shape> known_;
    std::vector<TopoDS_Shape> solids_;
};

/// Such as "-0.1", "0" or "+0.25".
std::string DifferenceText(double value) {
    const long hundredths = std::lround(value * 100.0);
    if (hundredths == 0) {
        return "0";
    }
    const long size = std::abs(hundredths);
    std::string text = (hundredths < 0 ? "-" : "+") + std::to_string(size / 100);
    if (size % 100 != 0) {
        text += "." + std::to_string(size / 10 % 10);
        if (size % 10 != 0) {
            text += std::to_string(size % 10);
        }
    }
    return text;
}

} // namespace

Result<HingeHalves> MakePrintHinge(const PrintHingeSpec& s) {
    using Halves = Result<HingeHalves>;
    if (s.knuckles < 3 || s.knuckles > 99 || s.knuckles % 2 == 0) {
        return Halves::Failure("Enter an odd number of knuckles, from 3 to 99");
    }
    if (s.clearance <= 0.0 || s.pin < kLeastPrintedWall) {
        return Halves::Failure("The hinge needs a clearance above 0 and a pin of at least 0.8 mm");
    }
    if (s.pin + 2.0 * (s.clearance + kLeastPrintedWall) > s.diameter) {
        return Halves::Failure("The knuckles are too thin around the pin");
    }
    if (s.thickness < kLeastPrintedWall || s.thickness > s.diameter) {
        return Halves::Failure("The leaves must be at least 0.8 mm thick, and not thicker than the knuckles");
    }
    const double step = s.length / s.knuckles, radius = 0.5 * s.diameter, c = s.clearance;
    if (step - c < 2.0 * kLeastPrintedWall) {
        return Halves::Failure("The knuckles are too short. Use fewer, or a longer hinge");
    }
    if (s.leaf < radius + c + kLeastPrintedWall) {
        return Halves::Failure("The leaves must reach out over the knuckles");
    }
    return Guarded("The hinge could not be made", [&]() {
        const Place flat{gp::Origin(), gp::DX(), gp::DZ()};
        const Place pin{gp_Pnt(0, 0, radius), gp::DY(), gp::DX()}; // Heights in it run along the pin.
        Half first, second;
        first.parts.push_back(Rod(pin, 0.5 * s.pin, {0.0, s.length}));
        second.gaps.push_back(Rod(pin, 0.5 * s.pin + c, {0.0, s.length}));
        for (int i = 0; i < s.knuckles; ++i) {
            const double from = i * step + (i > 0 ? 0.5 * c : 0.0), to = (i + 1) * step - (i + 1 < s.knuckles ? 0.5 * c : 0.0);
            const double low = i > 0 ? from - c : from - 1.0, high = i + 1 < s.knuckles ? to + c : to + 1.0;
            const TopoDS_Shape knuckle = Rod(pin, radius, {from, to});
            const TopoDS_Shape around = Rod(pin, radius + c, {low, high});
            if (i % 2 == 0) {
                first.parts.push_back(knuckle);
                second.gaps.push_back(around);
                continue;
            }
            const auto tube = KernelAdapter::Boolean(WrapShape(knuckle), WrapShape(Rod(pin, 0.5 * s.pin + c, {from, to})), BooleanOp::Cut);
            if (!tube) {
                return Halves::Failure(tube.error);
            }
            second.parts.push_back(UnwrapShape(tube.value));
            first.gaps.push_back(around);
        }
        // The leaves start beside the pin, so that each one holds its knuckles with all of its thickness.
        const auto one = Joined(first, Block(flat, {0.0, s.length}, {-s.leaf, -c}, {0.0, s.thickness}));
        const auto other = Joined(second, Block(flat, {0.0, s.length}, {c, s.leaf}, {0.0, s.thickness}));
        return one && other ? Halves::Success({one.value, other.value}) : Halves::Failure(one ? other.error : one.error);
    });
}

Result<Shape> MakeFitCoupon(const FitCouponSpec& s) {
    if (s.count < 2 || s.count > 20) {
        return Out::Failure("Enter 2 to 20 sizes");
    }
    if (!(s.step >= 0.01) || s.diameter + s.first < 0.5) {
        return Out::Failure("The steps must be at least 0.01 mm, and the smallest size at least 0.5 mm");
    }
    if (s.thickness < 2.0 * kLeastPrintedWall) {
        return Out::Failure("The plate must be at least 1.6 mm thick");
    }
    return Guarded("The plate could not be made", [&]() {
        constexpr double kLetters = 3.0, kEngraved = 0.4;
        const double largest = s.diameter + s.first + s.step * (s.count - 1);
        const double pitch = std::max(largest + 4.0, 8.0); // A label of two digits stays easy to read.
        const Place flat{gp::Origin(), gp::DX(), gp::DZ()};
        TopoDS_Shape plate = Block(flat, {0.0, pitch * s.count + 2.0}, {0.0, largest + kLetters + 6.0}, {0.0, s.thickness});
        std::vector<TopoDS_Shape> rods;
        Labels labels(kEngraved);
        for (int i = 0; i < s.count; ++i) {
            const double difference = s.first + s.step * i, size = s.diameter + difference;
            const double x = 1.0 + pitch * (i + 0.5);
            const Place there{gp_Pnt(x, kLetters + 4.0 + 0.5 * largest, 0.0), gp::DX(), gp::DZ()};
            const double top = s.pegs ? s.thickness + std::max(5.0, size) : s.thickness;
            rods.push_back(Rod(there, 0.5 * size, {s.pegs ? 0.5 * s.thickness : 0.0, top}));
            labels.Add(DifferenceText(difference), x, 1.5, s.thickness, kLetters, pitch - 1.0);
        }
        auto cuts = labels.Solids();
        if (s.pegs) {
            rods.push_back(plate);
            const auto joined = print::United(rods);
            if (!joined) {
                return joined;
            }
            plate = UnwrapShape(joined.value);
        } else {
            cuts.insert(cuts.end(), rods.begin(), rods.end());
        }
        const auto tool = print::Together(cuts);
        return tool ? KernelAdapter::Boolean(WrapShape(plate), tool.value, BooleanOp::Cut) : tool;
    });
}

} // namespace spark3d::kernel
