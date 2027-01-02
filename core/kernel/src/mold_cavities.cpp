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

namespace {

/// Makes a mold with several cavities
class MoldOfMany {
public:
    MoldOfMany(const Shape& part, const MoldSpec& spec, const SlideSpec& slides, const CavityLayout& layout)
        : part_(part), spec_(spec), slides_(slides), layout_(layout) {}

    Result<CavityMold> Run();

private:
    using Out = Result<CavityMold>;

    std::string PlaceCavities();
    std::string CopyCavities();

    const Shape& part_;
    const MoldSpec& spec_;
    const SlideSpec& slides_;
    const CavityLayout& layout_;
    Result<Shape> grown_;
    int axis_ = 0;
    Result<SlideMold> single_;
    std::array<int, 2> across_;
    std::array<int, 2> counts_;
    std::array<double, 2> low_{}; // Of the part
    std::array<double, 2> high_{};
    std::vector<Cell> cells_;
    Axis3 middle_{};
    std::vector<Shape> cavities_;
    std::vector<Shape> cores_;
    std::vector<Shape> parts_;
    CavityMold result_;
    const char* kFailed_ = nullptr;
};

Result<CavityMold> MoldOfMany::Run() {
    if (layout_.columns < 1 || layout_.rows < 1 || layout_.columns > kMostCavities || layout_.rows > kMostCavities ||
        layout_.columns * layout_.rows > kMostCavities) {
        return Out::Failure("A mold can have 1 to " + std::to_string(kMostCavities) + " cavities");
    }
    grown_ = spec_.shrinkage == 0.0 ? Result<Shape>::Success(part_) : ScaleShape(part_, {}, 1.0 + spec_.shrinkage / 100.0);
    if (!grown_) {
        return Out::Failure(grown_.error);
    }
    if (layout_.columns * layout_.rows == 1) {
        auto mold = SplitMoldWithSlides(part_, spec_, slides_);
        return mold ? Out::Success({std::move(mold.value), grown_.value, 1}) : Out::Failure(mold.error);
    }
    axis_ = AxisOf(spec_.pull);
    if (axis_ < 0) {
        return Out::Failure("Several cavities need a mold that opens along X, Y or Z");
    }
    if ((layout_.columns > 1 && !(layout_.columnGap > 0.0)) || (layout_.rows > 1 && !(layout_.rowGap > 0.0))) {
        return Out::Failure("The parts in the mold need a distance between them");
    }
    if (!(spec_.sideMargin > 0.0)) {
        return Out::Failure("The margins of the mold block must be larger than zero");
    }

    if (const std::string problem = PlaceCavities(); !problem.empty()) {
        return Out::Failure(problem);
    }

    At(middle_.origin, across_[0]) = 0.5 * (low_[0] + high_[0]);
    At(middle_.origin, across_[1]) = 0.5 * (low_[1] + high_[1]);
    middle_.direction = spec_.pull;
    result_.cavities = layout_.columns * layout_.rows;
    kFailed_ = "The cavities could not be put into one block. Try another distance between the parts";
    if (const std::string problem = CopyCavities(); !problem.empty()) {
        return Out::Failure(problem);
    }
    const auto cavity = UniteSolids(cavities_);
    const auto core = UniteSolids(cores_);
    const auto all = MakeCompound(parts_);
    for (const auto& half : {cavity, core}) {
        if (!half || KernelAdapter::Validate(half.value).solidCount != 1) {
            return Out::Failure(kFailed_);
        }
    }
    const auto cavitySolid = LargestSolid(cavity.value);
    const auto coreSolid = LargestSolid(core.value);
    if (!cavitySolid || !coreSolid || !all) {
        return Out::Failure(kFailed_);
    }
    result_.mold.halves.cavity = cavitySolid.value;
    result_.mold.halves.core = coreSolid.value;
    result_.mold.halves.flat = true;
    result_.parts = all.value;
    return Out::Success(std::move(result_));
}

std::string MoldOfMany::PlaceCavities() {
    // Wide enough to be cut to size on every side
    MoldSpec one = spec_;
    one.sideMargin = std::max({spec_.sideMargin, layout_.columns > 1 ? 0.5 * layout_.columnGap : 0.0,
                               layout_.rows > 1 ? 0.5 * layout_.rowGap : 0.0}) +
                     1.0;
    single_ = SplitMoldWithSlides(part_, one, slides_);
    if (!single_) {
        return single_.error;
    }
    if (!single_.value.halves.flat) {
        return "Several cavities need a parting line that is flat, and that of this part has steps or curves";
    }
    const auto around = MakeCompound({single_.value.halves.cavity, single_.value.halves.core});
    const auto bounds = around ? KernelAdapter::ComputeBoundingBox(around.value) : Result<BoundingBox>::Failure(around.error);
    if (!bounds) {
        return bounds.error;
    }
    across_ = std::array<int, 2>{axis_ == 0 ? 1 : 0, axis_ == 2 ? 1 : 2};
    counts_ = std::array<int, 2>{layout_.columns, layout_.rows};
    const std::array<double, 2> gaps{layout_.columnGap, layout_.rowGap};
    for (std::size_t k = 0; k < 2; ++k) {
        low_[k] = At(bounds.value.min, across_[k]) + one.sideMargin;
        high_[k] = At(bounds.value.max, across_[k]) - one.sideMargin;
    }

    for (int row = 0; row < layout_.rows; ++row) {
        for (int column = 0; column < layout_.columns; ++column) {
            Cell cell{column, row, {}, {}};
            Vec3 from = bounds.value.min;
            Vec3 to = bounds.value.max;
            const std::array<int, 2> place{column, row};
            for (std::size_t k = 0; k < 2; ++k) {
                const double offset = place[k] * (high_[k] - low_[k] + gaps[k]);
                At(cell.offset, across_[k]) = offset;
                At(from, across_[k]) = low_[k] + offset - (place[k] == 0 ? spec_.sideMargin : 0.5 * gaps[k]);
                At(to, across_[k]) = high_[k] + offset + (place[k] + 1 == counts_[k] ? spec_.sideMargin : 0.5 * gaps[k]);
            }
            At(from, axis_) -= 1.0;
            At(to, axis_) += 1.0;
            auto block = KernelAdapter::MakeBox(to.x - from.x, to.y - from.y, to.z - from.z, from);
            if (!block) {
                return block.error;
            }
            cell.block = std::move(block.value);
            cells_.push_back(std::move(cell));
        }
    }
    return {};
}

std::string MoldOfMany::CopyCavities() {
    for (const auto& cell : cells_) {
        const bool turn = layout_.turned && cell.column % 2 == 1;
        const auto placed = [&](const Shape& shape) {
            const auto turned = turn ? RotateShape(shape, middle_, 180.0) : Result<Shape>::Success(shape);
            return turned ? TranslateShape(turned.value, cell.offset) : turned;
        };
        const auto share = [&](const Shape& shape) {
            const auto moved = placed(shape);
            const auto cut = moved ? KernelAdapter::Boolean(moved.value, cell.block, BooleanOp::Common) : moved;
            const auto solid = cut ? LargestSolid(cut.value) : cut;
            return solid && KernelAdapter::Validate(cut.value).solidCount == 1 ? solid : Result<Shape>::Failure(kFailed_);
        };
        const auto cavity = share(single_.value.halves.cavity);
        const auto core = share(single_.value.halves.core);
        const auto copy = placed(grown_.value);
        if (!cavity || !core || !copy) {
            return kFailed_;
        }
        cavities_.push_back(cavity.value);
        cores_.push_back(core.value);
        parts_.push_back(copy.value);
        for (const auto& slide : single_.value.slides) {
            Vec3 out = slide.out;
            const std::array<int, 2> place{cell.column, cell.row};
            for (std::size_t k = 0; k < 2; ++k) {
                double& way = At(out, across_[k]);
                way = turn ? -way : way;
                if ((way > 1.0e-6 && place[k] + 1 < counts_[k]) || (way < -1.0e-6 && place[k] > 0)) {
                    return "A slide would run into the next part. Slides have to leave the block at its outside: use one "
                           "column or row across their way, or two columns with every second one turned";
                }
            }
            const auto shape = share(slide.shape);
            if (!shape) {
                return kFailed_;
            }
            result_.mold.slides.push_back({shape.value, out});
        }
        for (const auto& line : single_.value.halves.partingLines) {
            std::vector<Vec3> points;
            for (Vec3 point : line) {
                for (std::size_t k = 0; k < 2; ++k) {
                    double& value = At(point, across_[k]);
                    value = (turn ? low_[k] + high_[k] - value : value) + At(cell.offset, across_[k]);
                }
                points.push_back(point);
            }
            result_.mold.halves.partingLines.push_back(std::move(points));
        }
    }
    return {};
}

} // namespace

Result<CavityMold> SplitMoldForMany(const Shape& part, const MoldSpec& spec, const SlideSpec& slides, const CavityLayout& layout) {
    return MoldOfMany(part, spec, slides, layout).Run();
}

} // namespace spark3d::kernel
