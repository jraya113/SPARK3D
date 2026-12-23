// Several cavities in one mold. The mold of one part is made, cut to its share of the block and repeated.
#include "spark3d/kernel/mold_cavities.hpp"

#include "mold_parts.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <algorithm>
#include <array>
#include <string>
#include <utility>

namespace spark3d::kernel {

namespace {

using namespace mold;

/// The place of one copy, and its share of the block.
struct Cell {
    int column = 0;
    int row = 0;
    Vec3 offset{};
    Shape block;
};

} // namespace

Result<CavityMold> SplitMoldForMany(const Shape& part, const MoldSpec& spec, const SlideSpec& slides, const CavityLayout& layout) {
    using Out = Result<CavityMold>;
    if (layout.columns < 1 || layout.rows < 1 || layout.columns > kMostCavities || layout.rows > kMostCavities ||
        layout.columns * layout.rows > kMostCavities) {
        return Out::Failure("A mold can have 1 to " + std::to_string(kMostCavities) + " cavities");
    }
    const auto grown = spec.shrinkage == 0.0 ? Result<Shape>::Success(part) : ScaleShape(part, {}, 1.0 + spec.shrinkage / 100.0);
    if (!grown) {
        return Out::Failure(grown.error);
    }
    if (layout.columns * layout.rows == 1) {
        auto mold = SplitMoldWithSlides(part, spec, slides);
        return mold ? Out::Success({std::move(mold.value), grown.value, 1}) : Out::Failure(mold.error);
    }
    const int axis = AxisOf(spec.pull);
    if (axis < 0) {
        return Out::Failure("Several cavities need a mold that opens along X, Y or Z");
    }
    if ((layout.columns > 1 && !(layout.columnGap > 0.0)) || (layout.rows > 1 && !(layout.rowGap > 0.0))) {
        return Out::Failure("The parts in the mold need a distance between them");
    }
    if (!(spec.sideMargin > 0.0)) {
        return Out::Failure("The margins of the mold block must be larger than zero");
    }

    // Wide enough to be cut to size on every side
    MoldSpec one = spec;
    one.sideMargin = std::max({spec.sideMargin, layout.columns > 1 ? 0.5 * layout.columnGap : 0.0, layout.rows > 1 ? 0.5 * layout.rowGap : 0.0}) + 1.0;
    const auto single = SplitMoldWithSlides(part, one, slides);
    if (!single) {
        return Out::Failure(single.error);
    }
    if (!single.value.halves.flat) {
        return Out::Failure("Several cavities need a parting line that is flat, and that of this part has steps or curves");
    }
    const auto around = MakeCompound({single.value.halves.cavity, single.value.halves.core});
    const auto bounds = around ? KernelAdapter::ComputeBoundingBox(around.value) : Result<BoundingBox>::Failure(around.error);
    if (!bounds) {
        return Out::Failure(bounds.error);
    }
    const std::array<int, 2> across{axis == 0 ? 1 : 0, axis == 2 ? 1 : 2};
    const std::array<int, 2> counts{layout.columns, layout.rows};
    const std::array<double, 2> gaps{layout.columnGap, layout.rowGap};
    std::array<double, 2> low{};  // Of the part
    std::array<double, 2> high{};
    for (std::size_t k = 0; k < 2; ++k) {
        low[k] = At(bounds.value.min, across[k]) + one.sideMargin;
        high[k] = At(bounds.value.max, across[k]) - one.sideMargin;
    }

    std::vector<Cell> cells;
    for (int row = 0; row < layout.rows; ++row) {
        for (int column = 0; column < layout.columns; ++column) {
            Cell cell{column, row, {}, {}};
            Vec3 from = bounds.value.min;
            Vec3 to = bounds.value.max;
            const std::array<int, 2> place{column, row};
            for (std::size_t k = 0; k < 2; ++k) {
                const double offset = place[k] * (high[k] - low[k] + gaps[k]);
                At(cell.offset, across[k]) = offset;
                At(from, across[k]) = low[k] + offset - (place[k] == 0 ? spec.sideMargin : 0.5 * gaps[k]);
                At(to, across[k]) = high[k] + offset + (place[k] + 1 == counts[k] ? spec.sideMargin : 0.5 * gaps[k]);
            }
            At(from, axis) -= 1.0;
            At(to, axis) += 1.0;
            auto block = KernelAdapter::MakeBox(to.x - from.x, to.y - from.y, to.z - from.z, from);
            if (!block) {
                return Out::Failure(block.error);
            }
            cell.block = std::move(block.value);
            cells.push_back(std::move(cell));
        }
    }

    Axis3 middle{};
    At(middle.origin, across[0]) = 0.5 * (low[0] + high[0]);
    At(middle.origin, across[1]) = 0.5 * (low[1] + high[1]);
    middle.direction = spec.pull;
    std::vector<Shape> cavities;
    std::vector<Shape> cores;
    std::vector<Shape> parts;
    CavityMold result;
    result.cavities = layout.columns * layout.rows;
    constexpr const char* kFailed = "The cavities could not be put into one block. Try another distance between the parts";
    for (const auto& cell : cells) {
        const bool turn = layout.turned && cell.column % 2 == 1;
        const auto placed = [&](const Shape& shape) {
            const auto turned = turn ? RotateShape(shape, middle, 180.0) : Result<Shape>::Success(shape);
            return turned ? TranslateShape(turned.value, cell.offset) : turned;
        };
        const auto share = [&](const Shape& shape) {
            const auto moved = placed(shape);
            const auto cut = moved ? KernelAdapter::Boolean(moved.value, cell.block, BooleanOp::Common) : moved;
            const auto solid = cut ? LargestSolid(cut.value) : cut;
            return solid && KernelAdapter::Validate(cut.value).solidCount == 1 ? solid : Result<Shape>::Failure(kFailed);
        };
        const auto cavity = share(single.value.halves.cavity);
        const auto core = share(single.value.halves.core);
        const auto copy = placed(grown.value);
        if (!cavity || !core || !copy) {
            return Out::Failure(kFailed);
        }
        cavities.push_back(cavity.value);
        cores.push_back(core.value);
        parts.push_back(copy.value);
        for (const auto& slide : single.value.slides) {
            Vec3 out = slide.out;
            const std::array<int, 2> place{cell.column, cell.row};
            for (std::size_t k = 0; k < 2; ++k) {
                double& way = At(out, across[k]);
                way = turn ? -way : way;
                if ((way > 1.0e-6 && place[k] + 1 < counts[k]) || (way < -1.0e-6 && place[k] > 0)) {
                    return Out::Failure("A slide would run into the next part. Slides have to leave the block at its outside: use one "
                                        "column or row across their way, or two columns with every second one turned");
                }
            }
            const auto shape = share(slide.shape);
            if (!shape) {
                return Out::Failure(kFailed);
            }
            result.mold.slides.push_back({shape.value, out});
        }
        for (const auto& line : single.value.halves.partingLines) {
            std::vector<Vec3> points;
            for (Vec3 point : line) {
                for (std::size_t k = 0; k < 2; ++k) {
                    double& value = At(point, across[k]);
                    value = (turn ? low[k] + high[k] - value : value) + At(cell.offset, across[k]);
                }
                points.push_back(point);
            }
            result.mold.halves.partingLines.push_back(std::move(points));
        }
    }
    const auto cavity = UniteSolids(cavities);
    const auto core = UniteSolids(cores);
    const auto all = MakeCompound(parts);
    for (const auto& half : {cavity, core}) {
        if (!half || KernelAdapter::Validate(half.value).solidCount != 1) {
            return Out::Failure(kFailed);
        }
    }
    const auto cavitySolid = LargestSolid(cavity.value);
    const auto coreSolid = LargestSolid(core.value);
    if (!cavitySolid || !coreSolid || !all) {
        return Out::Failure(kFailed);
    }
    result.mold.halves.cavity = cavitySolid.value;
    result.mold.halves.core = coreSolid.value;
    result.mold.halves.flat = true;
    result.parts = all.value;
    return Out::Success(std::move(result));
}

} // namespace spark3d::kernel
