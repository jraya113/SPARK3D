#include "spark3d/machining/nesting.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <numbers>
#include <numeric>
#include <optional>
#include <utility>

namespace spark3d::machining {

namespace {

using kernel::Vec2;
constexpr int kMostParts = 5000;

/// Squares that are taken, 64 in a word
class Mask {
public:
    Mask(int columns, int rows)
        : columns_(columns), rows_(rows), words_((columns + 63) / 64),
          bits_(static_cast<std::size_t>(words_) * static_cast<std::size_t>(rows), 0) {}

    [[nodiscard]] int Columns() const noexcept { return columns_; }
    [[nodiscard]] int Rows() const noexcept { return rows_; }
    void Set(int column, int row) {
        if (column >= 0 && row >= 0 && column < columns_ && row < rows_) {
            bits_[Word(column, row)] |= std::uint64_t{1} << (column % 64);
        }
    }
    [[nodiscard]] bool Hits(const Mask& other, int column, int row) const {
        for (int r = 0; r < other.rows_; ++r) {
            for (int w = 0; w < other.words_; ++w) {
                if ((Shifted(column + w * 64, row + r) & other.bits_[other.Word(w * 64, r)]) != 0) {
                    return true;
                }
            }
        }
        return false;
    }
    void Add(const Mask& other, int column, int row) {
        for (int r = 0; r < other.rows_; ++r) {
            for (int c = 0; c < other.columns_; ++c) {
                if ((other.bits_[other.Word(c, r)] >> (c % 64) & 1U) != 0) {
                    Set(column + c, row + r);
                }
            }
        }
    }

private:
    [[nodiscard]] std::size_t Word(int column, int row) const {
        return static_cast<std::size_t>(row) * static_cast<std::size_t>(words_) + static_cast<std::size_t>(column / 64);
    }
    /// 64 squares from this column on. Those outside are free.
    [[nodiscard]] std::uint64_t Shifted(int column, int row) const {
        if (row < 0 || row >= rows_ || column >= columns_) {
            return 0;
        }
        const std::uint64_t low = bits_[Word(column, row)];
        const int by = column % 64;
        if (by == 0) {
            return low;
        }
        const std::uint64_t high = column / 64 + 1 < words_ ? bits_[Word(column, row) + 1] : 0;
        return (low >> by) | (high << (64 - by));
    }

    int columns_;
    int rows_;
    int words_;
    std::vector<std::uint64_t> bits_;
};

std::vector<Vec2> PointsOn(const kernel::PathLoop& loop, double step) {
    std::vector<Vec2> out;
    for (const auto& piece : loop) {
        const int count = std::max(static_cast<int>(std::ceil(piece.Length() / step)), 1);
        for (int i = 0; i < count; ++i) {
            out.push_back(piece.At(static_cast<double>(i) / count));
        }
    }
    return out;
}

/// The squares that the part touches when it is `grown` all around. Its corner is `pad` squares inside the mask.
Mask MaskOf(const kernel::FlatOutline& outline, double cell, double grown, int pad) {
    const auto extent = ExtentOf(outline.border);
    Mask mask(static_cast<int>(std::ceil((extent.max.u - extent.min.u) / cell)) + 2 * pad,
              static_cast<int>(std::ceil((extent.max.v - extent.min.v) / cell)) + 2 * pad);
    std::vector<std::vector<Vec2>> loops{PointsOn(outline.border, cell / 2.0)};
    for (const auto& hole : outline.holes) {
        loops.push_back(PointsOn(hole, cell / 2.0));
    }
    const auto x = [&](double u) { return (u - extent.min.u) / cell + pad; };
    const auto y = [&](double v) { return (v - extent.min.v) / cell + pad; };
    // Half the diagonal of a square, and half the way between two points
    const double reach = grown / cell + std::numbers::sqrt2 / 2.0 + 0.25;
    std::vector<std::vector<double>> crossings(static_cast<std::size_t>(mask.Rows()));
    for (const auto& points : loops) {
        for (std::size_t i = 0; i < points.size(); ++i) {
            const Vec2 a{x(points[i].u), y(points[i].v)};
            const auto& next = points[(i + 1) % points.size()];
            const Vec2 b{x(next.u), y(next.v)};
            for (int row = static_cast<int>(std::floor(a.v - reach)); row <= static_cast<int>(std::ceil(a.v + reach)); ++row) {
                for (int column = static_cast<int>(std::floor(a.u - reach)); column <= static_cast<int>(std::ceil(a.u + reach)); ++column) {
                    if (std::hypot(column + 0.5 - a.u, row + 0.5 - a.v) <= reach) {
                        mask.Set(column, row);
                    }
                }
            }
            const int last = std::min(static_cast<int>(std::ceil(std::max(a.v, b.v))), mask.Rows() - 1);
            for (int row = std::max(static_cast<int>(std::floor(std::min(a.v, b.v))) - 1, 0); row <= last; ++row) {
                const double middle = row + 0.5;
                if ((a.v <= middle) != (b.v <= middle)) {
                    crossings[static_cast<std::size_t>(row)].push_back(a.u + (b.u - a.u) * (middle - a.v) / (b.v - a.v));
                }
            }
        }
    }
    for (int row = 0; row < mask.Rows(); ++row) {
        auto& at = crossings[static_cast<std::size_t>(row)];
        std::sort(at.begin(), at.end());
        for (std::size_t i = 0; i + 1 < at.size(); i += 2) {
            for (int column = static_cast<int>(std::ceil(at[i] - 0.5)); column + 0.5 <= at[i + 1]; ++column) {
                mask.Set(column, row);
            }
        }
    }
    return mask;
}

struct Turned {
    int quarters = 0;
    Extent extent;
    Mask thin;  // To look for a place
    Mask thick; // With the gap, to keep others away
};

class Nester {
public:
    Nester(const std::vector<FlatPart>& parts, const Sheet& sheet, const std::atomic<bool>* cancel)
        : parts_(parts), sheet_(sheet), cancel_(cancel), cell_(std::clamp(std::max(sheet.width, sheet.depth) / 1500.0, 0.25, 5.0)),
          pad_(static_cast<int>(std::ceil(sheet.gap / cell_)) + 2) {}

    Nest Run();

private:
    struct Spot {
        int column = 0;
        int row = 0;
    };

    [[nodiscard]] std::optional<Spot> Find(int sheet, std::size_t part, const Turned& turned);
    [[nodiscard]] bool Place(std::size_t part, Nest& nest);
    [[nodiscard]] const std::vector<Turned>& WaysOf(std::size_t part);
    [[nodiscard]] int Room(double length, double needed) const {
        return static_cast<int>(std::floor((length - 2.0 * sheet_.margin - needed) / cell_ + 1.0e-6));
    }

    const std::vector<FlatPart>& parts_;
    const Sheet& sheet_;
    const std::atomic<bool>* cancel_;
    double cell_;
    int pad_;
    std::vector<Mask> sheets_;
    std::map<std::size_t, std::vector<Turned>> ways_;
    std::map<std::array<int, 3>, int> tried_; // Sheets only get fuller, so the next search goes on from this column
};

const std::vector<Turned>& Nester::WaysOf(std::size_t part) {
    auto& ways = ways_[part];
    if (ways.empty()) {
        for (int quarters = 0; quarters < (parts_[part].canTurn ? 4 : 1); ++quarters) {
            const auto outline = Placed(parts_[part].outline, {part, 0, quarters, {}});
            ways.push_back({quarters, ExtentOf(outline.border), MaskOf(outline, cell_, 0.0, pad_), MaskOf(outline, cell_, sheet_.gap, pad_)});
        }
    }
    return ways;
}

std::optional<Nester::Spot> Nester::Find(int sheet, std::size_t part, const Turned& turned) {
    const int columns = Room(sheet_.width, turned.extent.max.u - turned.extent.min.u);
    const int rows = Room(sheet_.depth, turned.extent.max.v - turned.extent.min.v);
    auto& first = tried_[{sheet, static_cast<int>(part), turned.quarters}];
    for (; first <= columns; ++first) {
        for (int row = 0; row <= rows; ++row) {
            // The mask of the sheet begins `pad_` squares before the margin, like that of the part
            if (!sheets_[static_cast<std::size_t>(sheet)].Hits(turned.thin, first, row)) {
                return Spot{first, row};
            }
        }
    }
    return std::nullopt;
}

bool Nester::Place(std::size_t part, Nest& nest) {
    for (int sheet = 0; sheet < sheet_.most; ++sheet) {
        if (sheet == static_cast<int>(sheets_.size())) {
            sheets_.emplace_back(static_cast<int>(std::ceil((sheet_.width - 2.0 * sheet_.margin) / cell_)) + 2 * pad_,
                                 static_cast<int>(std::ceil((sheet_.depth - 2.0 * sheet_.margin) / cell_)) + 2 * pad_);
        }
        const Turned* best = nullptr;
        Spot spot;
        double least = std::numeric_limits<double>::infinity();
        for (const auto& turned : WaysOf(part)) {
            if (const auto found = Find(sheet, part, turned)) {
                // As far to the left as possible, and then to the front
                const double right = found->column * cell_ + turned.extent.max.u - turned.extent.min.u;
                const double back = found->row * cell_ + turned.extent.max.v - turned.extent.min.v;
                if (const double cost = right + back * 1.0e-3; cost < least) {
                    least = cost;
                    best = &turned;
                    spot = *found;
                }
            }
        }
        if (best != nullptr) {
            sheets_[static_cast<std::size_t>(sheet)].Add(best->thick, spot.column, spot.row);
            nest.placements.push_back({part, sheet, best->quarters,
                                       {sheet_.margin + spot.column * cell_ - best->extent.min.u,
                                        sheet_.margin + spot.row * cell_ - best->extent.min.v}});
            nest.sheets = std::max(nest.sheets, sheet + 1);
            return true;
        }
        if (sheet + 1 == static_cast<int>(sheets_.size()) && nest.sheets <= sheet) {
            return false; // It does not even fit on an empty one
        }
    }
    return false;
}

Nest Nester::Run() {
    Nest nest;
    nest.missing.assign(parts_.size(), 0);
    std::vector<std::size_t> order(parts_.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(),
                     [&](std::size_t a, std::size_t b) { return parts_[a].outline.area > parts_[b].outline.area; });
    for (const auto part : order) {
        for (int i = 0; i < parts_[part].quantity; ++i) {
            if (cancel_ != nullptr && *cancel_) {
                return nest;
            }
            if (!Place(part, nest)) {
                nest.missing[part] = parts_[part].quantity - i;
                break;
            }
        }
    }
    return nest;
}

std::string ProblemOf(const std::vector<FlatPart>& parts, const Sheet& sheet) {
    const auto good = [](double value) { return std::isfinite(value) && value > 0.0 && value <= 50'000.0; };
    if (!good(sheet.width) || !good(sheet.depth) || !good(sheet.thickness)) {
        return "The sheet needs a width, a depth and a thickness.";
    }
    if (!(sheet.margin >= 0.0) || !(sheet.gap >= 0.0 && sheet.gap <= 1000.0) || sheet.width <= 2.0 * sheet.margin ||
        sheet.depth <= 2.0 * sheet.margin) {
        return "The margin and the gap do not fit on the sheet.";
    }
    if (sheet.most < 1 || sheet.most > 1000) {
        return "There must be between 1 and 1000 sheets.";
    }
    int count = 0;
    for (const auto& part : parts) {
        if (part.quantity < 0 || part.quantity > kMostParts || part.outline.border.empty()) {
            return "A part has no outline, or its quantity is not usable.";
        }
        count += part.quantity;
        if (count > kMostParts) {
            return "There are more than 5000 parts.";
        }
    }
    return count == 0 ? "There is nothing to cut." : "";
}

Vec2 Turn(const Vec2& p, int quarters) {
    switch ((quarters % 4 + 4) % 4) {
    case 1:
        return {-p.v, p.u};
    case 2:
        return {-p.u, -p.v};
    case 3:
        return {p.v, -p.u};
    default:
        return p;
    }
}

} // namespace

Nest NestParts(const std::vector<FlatPart>& parts, const Sheet& sheet, const std::atomic<bool>* cancel) {
    if (auto problem = ProblemOf(parts, sheet); !problem.empty()) {
        Nest nest;
        nest.missing.assign(parts.size(), 0);
        nest.problem = std::move(problem);
        return nest;
    }
    return Nester(parts, sheet, cancel).Run();
}

kernel::PathLoop Placed(const kernel::PathLoop& loop, const Placement& placement) {
    const auto move = [&](const Vec2& p) {
        const Vec2 turned = Turn(p, placement.quarters);
        return Vec2{turned.u + placement.shift.u, turned.v + placement.shift.v};
    };
    kernel::PathLoop out = loop;
    for (auto& piece : out) {
        piece.from = move(piece.from);
        piece.to = move(piece.to);
        piece.center = move(piece.center);
    }
    return out;
}

kernel::FlatOutline Placed(const kernel::FlatOutline& outline, const Placement& placement) {
    kernel::FlatOutline out = outline;
    out.border = Placed(outline.border, placement);
    for (auto& hole : out.holes) {
        hole = Placed(hole, placement);
    }
    return out;
}

Extent ExtentOf(const kernel::PathLoop& loop) {
    constexpr double kFar = std::numeric_limits<double>::infinity();
    Extent out{{kFar, kFar}, {-kFar, -kFar}};
    const auto take = [&](const Vec2& p) {
        out.min = {std::min(out.min.u, p.u), std::min(out.min.v, p.v)};
        out.max = {std::max(out.max.u, p.u), std::max(out.max.v, p.v)};
    };
    for (const auto& piece : loop) {
        take(piece.from);
        take(piece.to);
        if (piece.turn == 0.0) {
            continue;
        }
        const double start = std::atan2(piece.from.v - piece.center.v, piece.from.u - piece.center.u);
        for (int quarter = -8; quarter <= 8; ++quarter) { // The outermost points of a circle
            const double part = (quarter * std::numbers::pi / 2.0 - start) / piece.turn;
            if (part > 0.0 && part < 1.0) {
                take(piece.At(part));
            }
        }
    }
    return out;
}

} // namespace spark3d::machining
