#include "shapes.hpp"

#include "vectors.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace spark3d::scan {

namespace {

/// How many numbers a fit may change: tilt (2), place (2 or 3) and sizes.
std::size_t FreedomOf(RegionKind kind) {
    switch (kind) {
    case RegionKind::Plane: return 3;    // Tilt, height
    case RegionKind::Ball: return 4;     // Place, radius
    case RegionKind::Cylinder: return 5; // Tilt, place across the axis, radius
    case RegionKind::Cone: return 6;     // Tilt, place, angle
    case RegionKind::Ring: return 7;     // Tilt, place, both radii
    case RegionKind::Free: break;
    }
    return 0;
}

struct Frame {
    Vec3 u, v;
};

/// The shape after a small step. The numbers are lengths of about the size of the region.
FittedShape Moved(const FittedShape& from, const Frame& frame, double size, const std::vector<double>& step) {
    FittedShape to = from;
    const auto tilt = [&]() { to.axis = Unit(Add(Add(from.axis, frame.u, step[0] / size), frame.v, step[1] / size)); };
    switch (from.kind) {
    case RegionKind::Plane:
        tilt();
        to.origin = Add(from.origin, from.axis, step[2]);
        break;
    case RegionKind::Ball:
        to.origin = Add(Add(Add(from.origin, frame.u, step[0]), frame.v, step[1]), from.axis, step[2]);
        to.radius += step[3];
        break;
    case RegionKind::Cylinder:
        tilt();
        to.origin = Add(Add(from.origin, frame.u, step[2]), frame.v, step[3]);
        to.radius += step[4];
        break;
    case RegionKind::Cone:
        tilt();
        to.origin = Add(Add(Add(from.origin, frame.u, step[2]), frame.v, step[3]), from.axis, step[4]);
        to.halfAngle += step[5] / size;
        break;
    case RegionKind::Ring:
        tilt();
        to.origin = Add(Add(Add(from.origin, frame.u, step[2]), frame.v, step[3]), from.axis, step[4]);
        to.radius += step[5];
        to.tubeRadius += step[6];
        break;
    case RegionKind::Free: break;
    }
    return to;
}

/// Which of the numbers of `Moved` have to stay 0.
std::array<bool, 7> StepsHeld(RegionKind kind, const Held& h) {
    switch (kind) {
    case RegionKind::Plane: return {h.tilt, h.tilt, h.along};
    case RegionKind::Ball: return {h.across, h.across, h.along, h.radius};
    case RegionKind::Cylinder: return {h.tilt, h.tilt, h.across, h.across, h.radius};
    case RegionKind::Cone: return {h.tilt, h.tilt, h.across, h.across, h.along, h.angle};
    case RegionKind::Ring: return {h.tilt, h.tilt, h.across, h.across, h.along, h.radius, h.tubeRadius};
    case RegionKind::Free: break;
    }
    return {};
}

bool IsPossible(const FittedShape& shape) {
    constexpr double kMost = 1.0e7;
    const auto isSize = [](double r) { return std::isfinite(r) && r > 1.0e-6 && r < kMost; };
    if (!std::isfinite(shape.origin.x + shape.origin.y + shape.origin.z) || Norm(shape.origin) > kMost) {
        return false;
    }
    switch (shape.kind) {
    case RegionKind::Plane: return true;
    case RegionKind::Ball:
    case RegionKind::Cylinder: return isSize(shape.radius);
    case RegionKind::Cone: return shape.halfAngle > 0.01 && shape.halfAngle < 1.55;
    case RegionKind::Ring: return isSize(shape.radius) && isSize(shape.tubeRadius);
    case RegionKind::Free: break;
    }
    return false;
}

double SquaresOf(const FittedShape& shape, const std::vector<Vec3>& points) {
    double sum = 0.0;
    for (const auto& p : points) {
        const double d = shape.Distance(p);
        sum += d * d;
    }
    return sum;
}

Vec3 MiddleOf(const std::vector<Sample>& samples) {
    Vec3 middle;
    for (const auto& s : samples) {
        middle = Add(middle, s.point);
    }
    return Times(middle, 1.0 / static_cast<double>(samples.size()));
}

template <class Part>
Spread SpreadOver(const std::vector<Sample>& samples, const Vec3& middle, const Part& part) {
    std::array<double, 6> sums{};
    for (const auto& s : samples) {
        const Vec3 d = Minus(part(s), middle);
        sums[0] += d.x * d.x;
        sums[1] += d.x * d.y;
        sums[2] += d.x * d.z;
        sums[3] += d.y * d.y;
        sums[4] += d.y * d.z;
        sums[5] += d.z * d.z;
    }
    return SpreadOf(sums);
}

/// The circle or ball whose surface has these points, from a linear system. `axis` leaves out one direction.
std::optional<std::pair<Vec3, double>> RoundThrough(const std::vector<Sample>& samples, const std::optional<Vec3>& axis) {
    const Vec3 middle = MiddleOf(samples);
    const Vec3 u = axis ? SquareTo(*axis) : Vec3{1.0, 0.0, 0.0};
    const Vec3 v = axis ? Cross(*axis, u) : Vec3{0.0, 1.0, 0.0};
    const Vec3 w{0.0, 0.0, 1.0};
    const std::size_t n = axis ? 3 : 4;
    std::vector<double> a(n * n, 0.0);
    std::vector<double> b(n, 0.0);
    for (const auto& s : samples) {
        const Vec3 d = Minus(s.point, middle);
        std::array<double, 4> row{Dot(d, u), Dot(d, v), 1.0, 1.0};
        if (!axis) {
            row[2] = Dot(d, w);
        }
        double square = 0.0;
        for (std::size_t i = 0; i + 1 < n; ++i) {
            square += row[i] * row[i];
        }
        for (std::size_t i = 0; i < n; ++i) {
            for (std::size_t k = 0; k < n; ++k) {
                a[i * n + k] += row[i] * row[k];
            }
            b[i] += row[i] * square;
        }
    }
    if (!Solve(a, b, n)) {
        return std::nullopt;
    }
    Vec3 center = Add(Add(middle, u, 0.5 * b[0]), v, 0.5 * b[1]);
    double square = b[n - 1] + 0.25 * (b[0] * b[0] + b[1] * b[1]);
    if (!axis) {
        center = Add(center, w, 0.5 * b[2]);
        square += 0.25 * b[2] * b[2];
    }
    if (!(square > 0.0)) {
        return std::nullopt;
    }
    return std::pair{center, std::sqrt(square)};
}

} // namespace

bool Solve(std::vector<double> a, std::vector<double>& b, std::size_t n) {
    for (std::size_t col = 0; col < n; ++col) {
        std::size_t best = col;
        for (std::size_t row = col + 1; row < n; ++row) {
            best = std::abs(a[row * n + col]) > std::abs(a[best * n + col]) ? row : best;
        }
        if (!(std::abs(a[best * n + col]) > 1.0e-300)) {
            return false;
        }
        if (best != col) {
            for (std::size_t k = 0; k < n; ++k) {
                std::swap(a[col * n + k], a[best * n + k]);
            }
            std::swap(b[col], b[best]);
        }
        for (std::size_t row = col + 1; row < n; ++row) {
            const double factor = a[row * n + col] / a[col * n + col];
            for (std::size_t k = col; k < n; ++k) {
                a[row * n + k] -= factor * a[col * n + k];
            }
            b[row] -= factor * b[col];
        }
    }
    for (std::size_t row = n; row-- > 0;) {
        for (std::size_t k = row + 1; k < n; ++k) {
            b[row] -= a[row * n + k] * b[k];
        }
        b[row] /= a[row * n + row];
    }
    return true;
}

Spread SpreadOf(const std::array<double, 6>& sums) {
    // Turns the axes until nothing is left beside the diagonal (Jacobi).
    std::array<std::array<double, 3>, 3> m{{{sums[0], sums[1], sums[2]}, {sums[1], sums[3], sums[4]}, {sums[2], sums[4], sums[5]}}};
    std::array<std::array<double, 3>, 3> q{{{1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}}};
    constexpr std::array<std::array<std::size_t, 2>, 3> kPairs{{{0, 1}, {0, 2}, {1, 2}}};
    for (int round = 0; round < 30; ++round) {
        const double beside = std::abs(m[0][1]) + std::abs(m[0][2]) + std::abs(m[1][2]);
        if (beside <= 1.0e-15 * (std::abs(m[0][0]) + std::abs(m[1][1]) + std::abs(m[2][2]))) {
            break;
        }
        for (const auto& [i, j] : kPairs) {
            if (m[i][j] == 0.0) {
                continue;
            }
            const double theta = (m[j][j] - m[i][i]) / (2.0 * m[i][j]);
            const double t = (theta >= 0.0 ? 1.0 : -1.0) / (std::abs(theta) + std::sqrt(theta * theta + 1.0));
            const double c = 1.0 / std::sqrt(t * t + 1.0);
            const double s = t * c;
            for (std::size_t k = 0; k < 3; ++k) {
                const double a = m[k][i], b = m[k][j];
                m[k][i] = c * a - s * b;
                m[k][j] = s * a + c * b;
            }
            for (std::size_t k = 0; k < 3; ++k) {
                const double a = m[i][k], b = m[j][k];
                m[i][k] = c * a - s * b;
                m[j][k] = s * a + c * b;
                const double x = q[k][i], y = q[k][j];
                q[k][i] = c * x - s * y;
                q[k][j] = s * x + c * y;
            }
        }
    }
    std::array<std::size_t, 3> order{0, 1, 2};
    std::sort(order.begin(), order.end(), [&m](std::size_t a, std::size_t b) { return m[a][a] < m[b][b]; });
    Spread out;
    for (std::size_t i = 0; i < 3; ++i) {
        const std::size_t k = order[i];
        out.axes[i] = Unit({q[0][k], q[1][k], q[2][k]});
        out.amounts[i] = m[k][k];
    }
    return out;
}

double FittedShape::Distance(const Vec3& point) const {
    const Vec3 d = Minus(point, origin);
    switch (kind) {
    case RegionKind::Plane: return Dot(d, axis);
    case RegionKind::Ball: return Norm(d) - radius;
    case RegionKind::Cylinder: return Norm(Cross(d, axis)) - radius;
    case RegionKind::Cone: {
        // Both halves count, because a cone from few points may first open the wrong way.
        const double along = std::abs(Dot(d, axis));
        return Norm(Cross(d, axis)) * std::cos(halfAngle) - along * std::sin(halfAngle);
    }
    case RegionKind::Ring: return std::hypot(Norm(Cross(d, axis)) - radius, Dot(d, axis)) - tubeRadius;
    case RegionKind::Free: break;
    }
    return 0.0;
}

std::optional<FittedShape> Refine(const FittedShape& start, const std::vector<Sample>& samples, std::size_t most, const Held& held) {
    const std::size_t n = FreedomOf(start.kind);
    if (n == 0 || samples.size() < 2 * n) {
        return std::nullopt;
    }
    const std::size_t stride = (samples.size() + most - 1) / most;
    std::vector<Vec3> points;
    points.reserve(samples.size() / stride + 1);
    for (std::size_t i = 0; i < samples.size(); i += stride) {
        points.push_back(samples[i].point);
    }
    const Vec3 middle = MiddleOf(samples);
    double size = 0.0;
    for (const auto& p : points) {
        size = std::max(size, Norm(Minus(p, middle)));
    }
    if (!(size > 0.0) || !IsPossible(start)) {
        return std::nullopt;
    }
    FittedShape shape = start;
    // The nearer the origin is to the points, the less a tilt moves them.
    const auto bringNear = [&middle](FittedShape& each) {
        if (each.kind == RegionKind::Cylinder) {
            each.origin = Add(each.origin, each.axis, Dot(Minus(middle, each.origin), each.axis));
        } else if (each.kind == RegionKind::Plane) {
            each.origin = Add(middle, each.axis, -each.Distance(middle));
        }
    };
    bringNear(shape);
    double squares = SquaresOf(shape, points);
    double damping = 1.0e-4;
    std::vector<double> row(n);
    const double little = 1.0e-6 * size;
    const auto stays = StepsHeld(shape.kind, held);
    for (int round = 0; round < 60; ++round) {
        const Frame frame{SquareTo(shape.axis), Cross(shape.axis, SquareTo(shape.axis))};
        std::vector<FittedShape> ahead, back;
        for (std::size_t i = 0; i < n; ++i) {
            std::vector<double> step(n, 0.0);
            step[i] = little;
            ahead.push_back(Moved(shape, frame, size, step));
            step[i] = -little;
            back.push_back(Moved(shape, frame, size, step));
        }
        std::vector<double> a(n * n, 0.0);
        std::vector<double> b(n, 0.0);
        for (const auto& p : points) {
            const double d = shape.Distance(p);
            for (std::size_t i = 0; i < n; ++i) {
                row[i] = stays[i] ? 0.0 : (ahead[i].Distance(p) - back[i].Distance(p)) / (2.0 * little);
            }
            for (std::size_t i = 0; i < n; ++i) {
                for (std::size_t k = 0; k < n; ++k) {
                    a[i * n + k] += row[i] * row[k];
                }
                b[i] -= row[i] * d;
            }
        }
        bool better = false;
        double gain = 0.0;
        for (int attempt = 0; attempt < 12 && !better; ++attempt) {
            auto damped = a;
            for (std::size_t i = 0; i < n; ++i) {
                damped[i * n + i] += damping * a[i * n + i] + 1.0e-12 * static_cast<double>(points.size());
            }
            auto step = b;
            if (Solve(damped, step, n)) {
                FittedShape next = Moved(shape, frame, size, step);
                if (IsPossible(next)) {
                    const double after = SquaresOf(next, points);
                    if (after < squares) {
                        gain = squares - after;
                        squares = after;
                        bringNear(next);
                        shape = next;
                        better = true;
                        damping = std::max(1.0e-12, damping * 0.1);
                        continue;
                    }
                }
            }
            damping *= 10.0;
        }
        if (!better || gain <= 1.0e-8 * squares) {
            break;
        }
    }
    shape.error = std::sqrt(squares / static_cast<double>(points.size()));
    if (shape.kind == RegionKind::Cone && Dot(Minus(middle, shape.origin), shape.axis) < 0.0) {
        shape.axis = Times(shape.axis, -1.0); // From the tip to the wide end
    } else if (shape.kind == RegionKind::Plane) {
        double same = 0.0;
        for (const auto& s : samples) {
            same += Dot(s.normal, shape.axis);
        }
        shape.axis = same < 0.0 ? Times(shape.axis, -1.0) : shape.axis;
    }
    return shape;
}

Certainty CertaintyOf(const FittedShape& shape, const std::vector<Sample>& samples, double scatter) {
    Certainty out;
    const std::size_t n = FreedomOf(shape.kind);
    if (n == 0 || samples.empty()) {
        return out;
    }
    const Vec3 middle = MiddleOf(samples);
    double size = 0.0;
    for (const auto& s : samples) {
        size = std::max(size, Norm(Minus(s.point, middle)));
    }
    if (!(size > 0.0)) {
        return out;
    }
    FittedShape at = shape;
    if (shape.kind == RegionKind::Cylinder) {
        at.origin = Add(at.origin, at.axis, Dot(Minus(middle, at.origin), at.axis));
    } else if (shape.kind == RegionKind::Plane) {
        at.origin = Add(middle, at.axis, -at.Distance(middle));
    }
    const Frame frame{SquareTo(at.axis), Cross(at.axis, SquareTo(at.axis))};
    const double little = 1.0e-6 * size;
    std::vector<FittedShape> ahead, back;
    for (std::size_t i = 0; i < n; ++i) {
        std::vector<double> step(n, 0.0);
        step[i] = little;
        ahead.push_back(Moved(at, frame, size, step));
        step[i] = -little;
        back.push_back(Moved(at, frame, size, step));
    }
    std::vector<double> sums(n * n, 0.0);
    std::vector<double> row(n);
    const std::size_t stride = samples.size() / 20000 + 1;
    for (std::size_t s = 0; s < samples.size(); s += stride) {
        for (std::size_t i = 0; i < n; ++i) {
            row[i] = (ahead[i].Distance(samples[s].point) - back[i].Distance(samples[s].point)) / (2.0 * little);
        }
        for (std::size_t i = 0; i < n; ++i) {
            for (std::size_t k = 0; k < n; ++k) {
                sums[i * n + k] += row[i] * row[k] * static_cast<double>(stride);
            }
        }
    }
    // What is left about two of the numbers when the others, from `rest` on, follow them
    const auto about = [&](std::size_t first, std::size_t rest, double unit) {
        const std::size_t m = n - rest;
        std::array<double, 4> kept{sums[first * n + first], sums[first * n + first + 1], sums[(first + 1) * n + first], sums[(first + 1) * n + first + 1]};
        for (std::size_t c = 0; m > 0 && c < 2; ++c) {
            std::vector<double> inner(m * m), follow(m);
            for (std::size_t i = 0; i < m; ++i) {
                for (std::size_t k = 0; k < m; ++k) {
                    inner[i * m + k] = sums[(rest + i) * n + rest + k] + (i == k ? 1.0e-9 * static_cast<double>(samples.size()) : 0.0);
                }
                follow[i] = sums[(rest + i) * n + first + c];
            }
            if (Solve(inner, follow, m)) {
                for (std::size_t r = 0; r < 2; ++r) {
                    for (std::size_t i = 0; i < m; ++i) {
                        kept[r * 2 + c] -= sums[(first + r) * n + rest + i] * follow[i];
                    }
                }
            }
        }
        const std::array<std::array<double, 3>, 2> ways{{{frame.u.x, frame.u.y, frame.u.z}, {frame.v.x, frame.v.y, frame.v.z}}};
        std::array<double, 9> world{};
        for (std::size_t r = 0; r < 2; ++r) {
            for (std::size_t c = 0; c < 2; ++c) {
                for (std::size_t i = 0; i < 3; ++i) {
                    for (std::size_t k = 0; k < 3; ++k) {
                        world[i * 3 + k] += ways[r][i] * kept[r * 2 + c] * ways[c][k] * unit * unit / (scatter * scatter);
                    }
                }
            }
        }
        return world;
    };
    if (shape.kind != RegionKind::Ball) {
        out.tilt = about(0, 2, size);
    }
    if (shape.kind == RegionKind::Ball) {
        out.across = about(0, 2, 1.0);
    } else if (shape.kind != RegionKind::Plane) {
        out.across = about(2, 4, 1.0);
    }
    return out;
}

std::optional<FittedShape> Guess(RegionKind kind, const std::vector<Sample>& samples) {
    if (samples.size() < 3) {
        return std::nullopt;
    }
    FittedShape shape;
    shape.kind = kind;
    const Vec3 middle = MiddleOf(samples);
    const auto normalOf = [](const Sample& s) { return s.normal; };
    switch (kind) {
    case RegionKind::Plane:
        shape.origin = middle;
        shape.axis = SpreadOver(samples, middle, [](const Sample& s) { return s.point; }).axes[0];
        return shape;
    case RegionKind::Ball: {
        const auto round = RoundThrough(samples, std::nullopt);
        if (!round) {
            return std::nullopt;
        }
        shape.origin = round->first;
        shape.radius = round->second;
        return shape;
    }
    case RegionKind::Cylinder: {
        shape.axis = SpreadOver(samples, {}, normalOf).axes[0]; // Square to every normal
        const auto round = RoundThrough(samples, shape.axis);
        if (!round) {
            return std::nullopt;
        }
        shape.origin = round->first;
        shape.radius = round->second;
        return shape;
    }
    case RegionKind::Cone: {
        // All normals have the same angle to the axis, so their tips lie in a plane across it.
        Vec3 usual;
        for (const auto& s : samples) {
            usual = Add(usual, s.normal);
        }
        usual = Times(usual, 1.0 / static_cast<double>(samples.size()));
        shape.axis = SpreadOver(samples, usual, normalOf).axes[0];
        double lean = 0.0;
        for (const auto& s : samples) {
            lean += Dot(s.normal, shape.axis);
        }
        shape.halfAngle = std::asin(std::min(1.0, std::abs(lean / static_cast<double>(samples.size()))));
        // The planes that touch the cone all go through its tip.
        std::vector<double> a(9, 0.0);
        std::vector<double> b(3, 0.0);
        for (const auto& s : samples) {
            const std::array<double, 3> row{s.normal.x, s.normal.y, s.normal.z};
            const double at = Dot(s.normal, Minus(s.point, middle));
            for (std::size_t i = 0; i < 3; ++i) {
                for (std::size_t k = 0; k < 3; ++k) {
                    a[i * 3 + k] += row[i] * row[k];
                }
                b[i] += row[i] * at;
            }
        }
        if (!Solve(a, b, 3)) {
            return std::nullopt;
        }
        shape.origin = Add(middle, {b[0], b[1], b[2]});
        return shape;
    }
    case RegionKind::Ring:
    case RegionKind::Free: break;
    }
    return std::nullopt;
}

} // namespace spark3d::scan
