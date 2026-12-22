#include "spark3d/generators/keyways.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/outline_solids.hpp"

#include <array>
#include <cmath>

namespace spark3d::generators {

using kernel::KernelAdapter;
using kernel::Result;
using kernel::Shape;

std::optional<KeySize> KeyForShaft(double diameter) {
    struct Row {
        double upTo;
        KeySize size;
    };
    static constexpr std::array kRows{
        Row{8.0, {2, 2, 1.2, 1.0}},      Row{10.0, {3, 3, 1.8, 1.4}},    Row{12.0, {4, 4, 2.5, 1.8}},
        Row{17.0, {5, 5, 3.0, 2.3}},     Row{22.0, {6, 6, 3.5, 2.8}},    Row{30.0, {8, 7, 4.0, 3.3}},
        Row{38.0, {10, 8, 5.0, 3.3}},    Row{44.0, {12, 8, 5.0, 3.3}},   Row{50.0, {14, 9, 5.5, 3.8}},
        Row{58.0, {16, 10, 6.0, 4.3}},   Row{65.0, {18, 11, 7.0, 4.4}},  Row{75.0, {20, 12, 7.5, 4.9}},
        Row{85.0, {22, 14, 9.0, 5.4}},   Row{95.0, {25, 14, 9.0, 5.4}},  Row{110.0, {28, 16, 10.0, 6.4}},
        Row{130.0, {32, 18, 11.0, 7.4}},
    };
    if (diameter <= 6.0) {
        return std::nullopt;
    }
    for (const auto& row : kRows) {
        if (diameter <= row.upTo) {
            return row.size;
        }
    }
    return std::nullopt;
}

Result<Shape> MakeKey(const KeySize& size, double length) {
    const double straight = 0.5 * (length - size.width);
    if (straight <= 1.0e-6) {
        return Result<Shape>::Failure("The key must be longer than it is wide");
    }
    const double r = 0.5 * size.width;
    using Kind = kernel::SketchCurveKind;
    return kernel::ExtrudeOutline({{Kind::Line, {{-straight, -r}, {straight, -r}}, 0.0},
                                   {Kind::Arc, {{straight, 0.0}, {straight, -r}, {straight, r}}, 0.0},
                                   {Kind::Line, {{straight, r}, {-straight, r}}, 0.0},
                                   {Kind::Arc, {{-straight, 0.0}, {-straight, r}, {-straight, -r}}, 0.0}},
                                  size.height);
}

Result<Shape> CutHubKeyway(const Shape& hub, double bore, double from, double to) {
    const auto key = KeyForShaft(bore);
    if (!key) {
        return Result<Shape>::Failure("There is a standard keyway only for bores from 6 to 130 mm");
    }
    const auto groove = KernelAdapter::MakeBox(0.5 * bore + key->hubDepth, key->width, to - from,
                                               {0.0, -0.5 * key->width, from});
    return groove ? KernelAdapter::Boolean(hub, groove.value, kernel::BooleanOp::Cut) : groove;
}

} // namespace spark3d::generators
