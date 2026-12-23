#include "course.hpp"

#include <algorithm>
#include <cmath>

namespace spark3d::connect {

Vec3 Course::At(double length) const {
    const auto next = std::upper_bound(lengths.begin() + 1, lengths.end() - 1, length);
    const auto i = static_cast<std::size_t>(next - lengths.begin());
    const double part = lengths[i] > lengths[i - 1] ? (length - lengths[i - 1]) / (lengths[i] - lengths[i - 1]) : 0.0;
    return points[i - 1] + (points[i] - points[i - 1]) * std::clamp(part, 0.0, 1.0);
}

Vec3 Course::Direction(double length) const {
    const double step = Total() * 0.01;
    return Unit(At(std::min(Total(), length + step)) - At(std::max(0.0, length - step)));
}

Course MakeCourse(const std::vector<Vec3>& corners, const std::vector<double>& cuts) {
    std::vector<Vec3> line{corners.front()};
    for (std::size_t i = 1; i + 1 < corners.size(); ++i) {
        const Vec3 before = Unit(corners[i] - corners[i - 1]), after = Unit(corners[i + 1] - corners[i]);
        const double angle = std::acos(std::clamp(Dot(before, after), -1.0, 1.0));
        const double cut = i < cuts.size() ? cuts[i] : 0.0;
        // A corner that turns back has no arc.
        if (cut <= 0.0 || angle < 1.0e-3 || angle > 3.0) {
            line.push_back(corners[i]);
            continue;
        }
        const double radius = cut / std::tan(0.5 * angle);
        const Vec3 inwards = Unit(Across(after, before));
        const Vec3 middle = corners[i] - before * cut + inwards * radius;
        const int steps = std::max(2, static_cast<int>(std::ceil(angle / 0.07)));
        for (int k = 0; k <= steps; ++k) {
            const double a = angle * k / steps;
            line.push_back(middle + (before * std::sin(a) - inwards * std::cos(a)) * radius);
        }
    }
    line.push_back(corners.back());
    Course course;
    for (const auto& p : line) {
        if (course.points.empty() || Length(p - course.points.back()) > 1.0e-9) {
            course.lengths.push_back(course.points.empty() ? 0.0 : course.lengths.back() + Length(p - course.points.back()));
            course.points.push_back(p);
        }
    }
    if (course.points.size() == 1) { // So that it has a direction
        course.points.push_back(course.points.front());
        course.lengths.push_back(0.0);
    }
    return course;
}

} // namespace spark3d::connect
