#include "spark3d/machining/cut_grid.hpp"

#include <algorithm>
#include <cmath>

namespace spark3d::machining {

namespace {

/// Twice the area of the triangle a, b, (x, y), positive counter-clockwise
double Side(const kernel::Vec3& a, const kernel::Vec3& b, double x, double y) {
    return (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x);
}

int Cell(double value, int count) {
    return static_cast<int>(std::clamp(value, 0.0, static_cast<double>(count)));
}

void Raise(std::vector<float>& heights, const Grid& grid, const kernel::Vec3& a, const kernel::Vec3& b, const kernel::Vec3& c) {
    const double area = Side(a, b, c.x, c.y);
    if (std::abs(area) < 1.0e-14) {
        return; // Upright. The triangles beside it reach just as high.
    }
    const auto [left, right] = std::minmax({a.x, b.x, c.x});
    const auto [front, back] = std::minmax({a.y, b.y, c.y});
    const int firstColumn = Cell(std::ceil((left - grid.left) / grid.stepX - 0.5), grid.columns);
    const int endColumn = Cell(std::floor((right - grid.left) / grid.stepX - 0.5) + 1.0, grid.columns);
    const int firstRow = Cell(std::ceil((front - grid.front) / grid.stepY - 0.5), grid.rows);
    const int endRow = Cell(std::floor((back - grid.front) / grid.stepY - 0.5) + 1.0, grid.rows);
    constexpr double kEdge = -1.0e-9; // Places on the edge between two triangles belong to both
    for (int row = firstRow; row < endRow; ++row) {
        const double y = grid.Y(row);
        for (int column = firstColumn; column < endColumn; ++column) {
            const double x = grid.X(column);
            const double ofA = Side(b, c, x, y) / area;
            const double ofB = Side(c, a, x, y) / area;
            const double ofC = 1.0 - ofA - ofB;
            if (ofA >= kEdge && ofB >= kEdge && ofC >= kEdge) {
                auto& height = heights[grid.At(column, row)];
                height = std::max(height, static_cast<float>(ofA * a.z + ofB * b.z + ofC * c.z));
            }
        }
    }
}

class MeshMaker {
public:
    MeshMaker(const Stock& stock, double edge) : stock_(stock), edge_(edge) {}

    kernel::Triangles Make();

private:
    [[nodiscard]] bool Has(int column, int row) const {
        const auto& grid = stock_.grid;
        if (column < 0 || row < 0 || column >= grid.columns || row >= grid.rows) {
            return false;
        }
        const auto at = grid.At(column, row);
        return stock_.top[at] > stock_.bottom[at];
    }
    std::uint32_t Point(double x, double y, double z) {
        out_.points.push_back({x, y, z});
        return static_cast<std::uint32_t>(out_.points.size() - 1);
    }
    void Square(const std::array<kernel::Vec3, 4>& corners);
    void Lid(int column, int row, int endColumn, const std::vector<float>& heights, bool up);
    void Lids(int row, const std::vector<float>& heights, bool up);
    void Walls(int column, int row);
    void Wall(int column, int row, int side, double from, double to);

    const Stock& stock_;
    double edge_;
    kernel::Triangles out_;
};

void MeshMaker::Square(const std::array<kernel::Vec3, 4>& corners) {
    std::array<std::uint32_t, 4> at{};
    for (std::size_t i = 0; i < 4; ++i) {
        at[i] = Point(corners[i].x, corners[i].y, corners[i].z);
    }
    out_.corners.push_back({at[0], at[1], at[2]});
    out_.corners.push_back({at[0], at[2], at[3]});
}

void MeshMaker::Lid(int column, int row, int endColumn, const std::vector<float>& heights, bool up) {
    const auto& grid = stock_.grid;
    // The height at a corner of the fields is that of the fields around it that belong together
    const auto cornerHeight = [&](int cornerColumn, int cornerRow, int ownColumn) {
        const double own = heights[grid.At(ownColumn, row)];
        double sum = 0.0;
        int count = 0;
        for (const int r : {cornerRow - 1, cornerRow}) {
            for (const int c : {cornerColumn - 1, cornerColumn}) {
                if (Has(c, r) && std::abs(heights[grid.At(c, r)] - own) <= edge_) {
                    sum += heights[grid.At(c, r)];
                    ++count;
                }
            }
        }
        return count > 0 ? sum / count : own;
    };
    const double left = grid.left + column * grid.stepX;
    const double right = grid.left + endColumn * grid.stepX;
    const double front = grid.front + row * grid.stepY;
    const double back = front + grid.stepY;
    std::array<kernel::Vec3, 4> corners{{{left, front, cornerHeight(column, row, column)},
                                         {right, front, cornerHeight(endColumn, row, endColumn - 1)},
                                         {right, back, cornerHeight(endColumn, row + 1, endColumn - 1)},
                                         {left, back, cornerHeight(column, row + 1, column)}}};
    if (!up) {
        std::swap(corners[1], corners[3]);
    }
    Square(corners);
}

/// Fields beside each other that are level, also with the rows before and behind, become one rectangle
void MeshMaker::Lids(int row, const std::vector<float>& heights, bool up) {
    const auto& grid = stock_.grid;
    const auto isLevel = [&](int column) {
        const float own = heights[grid.At(column, row)];
        for (int r = std::max(row - 1, 0); r <= std::min(row + 1, grid.rows - 1); ++r) {
            for (int c = std::max(column - 1, 0); c <= std::min(column + 1, grid.columns - 1); ++c) {
                const float other = heights[grid.At(c, r)];
                if (other != own && std::abs(other - own) <= edge_) {
                    return false;
                }
            }
        }
        return true;
    };
    for (int column = 0; column < grid.columns;) {
        if (!Has(column, row)) {
            ++column;
            continue;
        }
        int end = column + 1;
        if (isLevel(column)) {
            while (end < grid.columns && Has(end, row) &&
                   heights[grid.At(end, row)] == heights[grid.At(column, row)] && isLevel(end)) {
                ++end;
            }
        }
        Lid(column, row, end, heights, up);
        column = end;
    }
}

/// `side` is 0 to 3 for right, back, left and front
void MeshMaker::Wall(int column, int row, int side, double from, double to) {
    const auto& grid = stock_.grid;
    const double left = grid.left + column * grid.stepX;
    const double right = left + grid.stepX;
    const double front = grid.front + row * grid.stepY;
    const double back = front + grid.stepY;
    const std::array<std::array<double, 4>, 4> ends{{{right, front, right, back},
                                                    {right, back, left, back},
                                                    {left, back, left, front},
                                                    {left, front, right, front}}};
    const auto& e = ends[static_cast<std::size_t>(side)];
    Square({{{e[0], e[1], from}, {e[2], e[3], from}, {e[2], e[3], to}, {e[0], e[1], to}}});
}

void MeshMaker::Walls(int column, int row) {
    constexpr std::array<std::array<int, 2>, 4> kSides{{{1, 0}, {0, 1}, {-1, 0}, {0, -1}}};
    const auto& grid = stock_.grid;
    const auto at = grid.At(column, row);
    const double top = stock_.top[at];
    const double bottom = stock_.bottom[at];
    for (int side = 0; side < 4; ++side) {
        const int c = column + kSides[static_cast<std::size_t>(side)][0];
        const int r = row + kSides[static_cast<std::size_t>(side)][1];
        if (!Has(c, r)) {
            Wall(column, row, side, bottom, top);
            continue;
        }
        const double otherTop = stock_.top[grid.At(c, r)];
        const double otherBottom = stock_.bottom[grid.At(c, r)];
        if (top - otherTop > edge_) {
            Wall(column, row, side, std::max(otherTop, bottom), top);
        }
        if (otherBottom - bottom > edge_) {
            Wall(column, row, side, bottom, std::min(otherBottom, top));
        }
    }
}

kernel::Triangles MeshMaker::Make() {
    for (int row = 0; row < stock_.grid.rows; ++row) {
        Lids(row, stock_.top, true);
        Lids(row, stock_.bottom, false);
        for (int column = 0; column < stock_.grid.columns; ++column) {
            if (Has(column, row)) {
                Walls(column, row);
            }
        }
    }
    return std::move(out_);
}

} // namespace

Grid GridOver(const kernel::BoundingBox& block, double step, std::size_t most) {
    Grid grid;
    grid.left = block.min.x;
    grid.front = block.min.y;
    const double width = block.SizeX();
    const double depth = block.SizeY();
    if (!(width > 0.0) || !(depth > 0.0) || !(step > 0.0) || !std::isfinite(width * depth)) {
        return grid;
    }
    step = std::max(step, std::sqrt(width * depth / static_cast<double>(std::max<std::size_t>(most, 1))));
    // A long and narrow block has at least one row, so its length needs a limit of its own
    const auto count = [&](double length) {
        return static_cast<int>(std::clamp(std::ceil(length / step - 1.0e-9), 1.0, static_cast<double>(most)));
    };
    grid.columns = count(width);
    grid.rows = count(depth);
    grid.stepX = width / grid.columns;
    grid.stepY = depth / grid.rows;
    return grid;
}

std::vector<float> HeightsOver(const kernel::Triangles& mesh, const Grid& grid) {
    std::vector<float> heights(grid.Count(), kNoHeight);
    for (const auto& corners : mesh.corners) {
        Raise(heights, grid, mesh.points[corners[0]], mesh.points[corners[1]], mesh.points[corners[2]]);
    }
    return heights;
}

double Stock::Volume() const noexcept {
    double sum = 0.0;
    for (std::size_t i = 0; i < top.size(); ++i) {
        sum += std::max(static_cast<double>(top[i]) - static_cast<double>(bottom[i]), 0.0);
    }
    return sum * grid.stepX * grid.stepY;
}

Stock FullBlock(const kernel::BoundingBox& block, const Grid& grid) {
    return {grid, std::vector<float>(grid.Count(), static_cast<float>(block.max.z)),
            std::vector<float>(grid.Count(), static_cast<float>(block.min.z))};
}

Stock TurnedOver(const Stock& stock) {
    Stock out = stock;
    const auto& grid = stock.grid;
    out.grid.front = -(grid.front + grid.rows * grid.stepY);
    for (int row = 0; row < grid.rows; ++row) {
        for (int column = 0; column < grid.columns; ++column) {
            const auto from = grid.At(column, row);
            const auto to = grid.At(column, grid.rows - 1 - row);
            out.top[to] = -stock.bottom[from];
            out.bottom[to] = -stock.top[from];
        }
    }
    return out;
}

kernel::Triangles MeshOf(const Stock& stock, double edge) {
    return MeshMaker(stock, edge).Make();
}

} // namespace spark3d::machining
