#include "swept_tool.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace spark3d::machining {

namespace {

constexpr double kPast = std::numeric_limits<double>::infinity();

double Lift(const Swept& body, double fromAxis) noexcept {
    if (body.corner <= 0.0) {
        return 0.0;
    }
    const double out = std::clamp(fromAxis - (body.radius - body.corner), 0.0, body.corner);
    return body.corner - std::sqrt(std::max(body.corner * body.corner - out * out, 0.0));
}

Columns Between(double low, double high, double start, double step, int count) noexcept {
    const auto place = [&](double value) {
        return static_cast<int>(std::clamp(value, 0.0, static_cast<double>(count)));
    };
    return {place(std::floor((low - start) / step - 0.5)), place(std::ceil((high - start) / step - 0.5) + 1.0)};
}

} // namespace

void AddPieces(const Motion& motion, const Tool& tool, std::vector<Piece>& pieces) {
    int count = 1;
    if (motion.turn != 0.0) {
        const double radius = std::hypot(motion.from.x - motion.center.u, motion.from.y - motion.center.v);
        const double step = 2.0 * std::acos(1.0 - std::min(0.002 / std::max(radius, 0.002), 1.0));
        count = static_cast<int>(std::clamp(std::ceil(std::abs(motion.turn) / step), 1.0, 1.0e5));
    }
    kernel::Vec3 from = motion.from;
    for (int i = 1; i <= count; ++i) {
        const kernel::Vec3 to = i == count ? motion.to : motion.At(static_cast<double>(i) / count);
        Piece piece;
        piece.motion = &motion;
        piece.tool = &tool;
        piece.from = from;
        piece.lowest = std::min(from.z, to.z);
        piece.length = std::hypot(to.x - from.x, to.y - from.y);
        if (piece.length > 1.0e-9) {
            piece.alongX = (to.x - from.x) / piece.length;
            piece.alongY = (to.y - from.y) / piece.length;
            piece.slope = (to.z - from.z) / piece.length;
        } else {
            piece.length = 0.0;
            piece.from.z = piece.lowest;
        }
        pieces.push_back(piece);
        from = to;
    }
}

double LowestOver(const Piece& piece, const Swept& body, double x, double y) noexcept {
    const double dx = x - piece.from.x;
    const double dy = y - piece.from.y;
    const double beside = dy * piece.alongX - dx * piece.alongY;
    const double ahead = dx * piece.alongX + dy * piece.alongY;
    const double halfSquared = body.radius * body.radius - beside * beside;
    if (halfSquared < 0.0) {
        return kPast;
    }
    const double half = std::sqrt(halfSquared);
    const double first = std::max(ahead - half, 0.0);
    const double last = std::min(ahead + half, piece.length);
    if (first > last) {
        return kPast;
    }
    const auto height = [&](double along) {
        return piece.from.z + piece.slope * along + body.above + Lift(body, std::hypot(beside, along - ahead));
    };
    if (piece.slope == 0.0) {
        return height(std::clamp(ahead, first, last));
    }
    if (body.corner <= 0.0) {
        return height(piece.slope > 0.0 ? first : last);
    }
    if (body.corner >= body.radius) { // A ball touches where its surface has the slope of the way
        const double back = piece.slope * half / std::sqrt(1.0 + piece.slope * piece.slope);
        return height(std::clamp(ahead - back, first, last));
    }
    double low = first;
    double high = last;
    for (int i = 0; i < 48; ++i) { // The height has a single lowest place
        const double a = low + (high - low) / 3.0;
        const double b = high - (high - low) / 3.0;
        (height(a) <= height(b) ? high : low) = height(a) <= height(b) ? b : a;
    }
    return height((low + high) / 2.0);
}

Columns RowsUnder(const Piece& piece, double radius, const Grid& grid) noexcept {
    const double end = piece.from.y + piece.alongY * piece.length;
    return Between(std::min(piece.from.y, end) - radius, std::max(piece.from.y, end) + radius, grid.front, grid.stepY,
                   grid.rows);
}

Columns ColumnsUnder(const Piece& piece, double radius, const Grid& grid, int row) noexcept {
    const double end = piece.from.x + piece.alongX * piece.length;
    double low = std::min(piece.from.x, end) - radius;
    double high = std::max(piece.from.x, end) + radius;
    if (piece.length > radius && std::abs(piece.alongY) > 1.0e-6) { // Only the strip along a slanted way
        const double middle = piece.from.x + (grid.Y(row) - piece.from.y) * piece.alongX / piece.alongY;
        const double wide = radius / std::abs(piece.alongY);
        low = std::max(low, middle - wide);
        high = std::min(high, middle + wide);
        if (low > high) {
            return {};
        }
    }
    return Between(low, high, grid.left, grid.stepX, grid.columns);
}

} // namespace spark3d::machining
