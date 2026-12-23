#include "free_space.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <queue>
#include <utility>

namespace spark3d::connect {

FreeSpace::FreeSpace(const Vec3& low, const Vec3& high) : low_(low) {
    constexpr double kMost = 50.0;
    const Vec3 size = high - low;
    side_ = std::max({size.x, size.y, size.z, 1.0e-6}) / kMost;
    const auto count = [&](double length) { return static_cast<std::size_t>(std::ceil(length / side_)) + 1; };
    nx_ = count(size.x);
    ny_ = count(size.y);
    nz_ = count(size.z);
    taken_.assign(nx_ * ny_ * nz_, 0);
}

std::size_t FreeSpace::IndexOf(const Vec3& p) const {
    const auto cell = [&](double at, double from, std::size_t count) {
        return static_cast<std::size_t>(std::clamp(std::floor((at - from) / side_), 0.0, static_cast<double>(count - 1)));
    };
    return (cell(p.x, low_.x, nx_) * ny_ + cell(p.y, low_.y, ny_)) * nz_ + cell(p.z, low_.z, nz_);
}

Vec3 FreeSpace::MiddleOf(std::size_t index) const {
    const auto at = [&](std::size_t i) { return (static_cast<double>(i) + 0.5) * side_; };
    return low_ + Vec3{at(index / (ny_ * nz_)), at(index / nz_ % ny_), at(index % nz_)};
}

void FreeSpace::Block(const kernel::Triangles& mesh, double distance) {
    const meshedit::DistanceField field(mesh);
    for (std::size_t i = 0; i < taken_.size(); ++i) {
        const Vec3 p = MiddleOf(i);
        if (taken_[i] == 0 && (field.NearestTo(p, distance).distance < distance || field.Winding(p) > 0.5)) {
            taken_[i] = 1;
        }
    }
}

void FreeSpace::Open(const Vec3& from, const Vec3& to, double distance) {
    const Vec3 along = to - from;
    const double length = Dot(along, along);
    for (std::size_t i = 0; i < taken_.size(); ++i) {
        const Vec3 p = MiddleOf(i);
        const double t = length > 0.0 ? std::clamp(Dot(p - from, along) / length, 0.0, 1.0) : 0.0;
        if (Length(p - from - along * t) < distance) {
            taken_[i] = 0;
        }
    }
}

bool FreeSpace::IsFree(const Vec3& p) const {
    return taken_[IndexOf(p)] == 0;
}

bool FreeSpace::IsFree(const Vec3& from, const Vec3& to) const {
    const int steps = static_cast<int>(Length(to - from) / (0.4 * side_)) + 1;
    for (int i = 0; i <= steps; ++i) {
        if (!IsFree(from + (to - from) * (static_cast<double>(i) / steps))) {
            return false;
        }
    }
    return true;
}

FreeSpace::Ways FreeSpace::WaysFrom(const Vec3& start) const {
    Ways ways{std::vector<double>(taken_.size(), kFar), std::vector<std::size_t>(taken_.size(), taken_.size())};
    using Entry = std::pair<double, std::size_t>;
    std::priority_queue<Entry, std::vector<Entry>, std::greater<>> open;
    const std::size_t first = IndexOf(start);
    ways.length[first] = 0.0;
    open.push({0.0, first});
    while (!open.empty()) {
        const auto [length, at] = open.top();
        open.pop();
        if (length > ways.length[at]) {
            continue;
        }
        const auto x = static_cast<std::ptrdiff_t>(at / (ny_ * nz_)), y = static_cast<std::ptrdiff_t>(at / nz_ % ny_), z = static_cast<std::ptrdiff_t>(at % nz_);
        for (std::ptrdiff_t dx = -1; dx <= 1; ++dx) {
            for (std::ptrdiff_t dy = -1; dy <= 1; ++dy) {
                for (std::ptrdiff_t dz = -1; dz <= 1; ++dz) {
                    const auto i = x + dx, j = y + dy, k = z + dz;
                    if (i < 0 || j < 0 || k < 0 || i >= static_cast<std::ptrdiff_t>(nx_) || j >= static_cast<std::ptrdiff_t>(ny_) || k >= static_cast<std::ptrdiff_t>(nz_)) {
                        continue;
                    }
                    const auto next = (static_cast<std::size_t>(i) * ny_ + static_cast<std::size_t>(j)) * nz_ + static_cast<std::size_t>(k);
                    const double total = length + side_ * std::sqrt(static_cast<double>(dx * dx + dy * dy + dz * dz));
                    if (taken_[next] == 0 && total < ways.length[next]) {
                        ways.length[next] = total;
                        ways.back[next] = at;
                        open.push({total, next});
                    }
                }
            }
        }
    }
    return ways;
}

std::vector<Vec3> FreeSpace::WayTo(const Ways& ways, const Vec3& start, const Vec3& end) const {
    std::vector<Vec3> all{end};
    for (std::size_t at = ways.back[IndexOf(end)]; at < taken_.size() && ways.back[at] < taken_.size(); at = ways.back[at]) {
        all.push_back(MiddleOf(at));
    }
    all.push_back(start);
    std::vector<Vec3> out{end};
    for (std::size_t from = 0; from + 1 < all.size();) {
        std::size_t to = all.size() - 1;
        while (to > from + 1 && !IsFree(all[from], all[to])) {
            --to;
        }
        out.push_back(all[to]);
        from = to;
    }
    return out;
}

std::vector<Vec3> FreeSpace::MeetingPlace(const std::vector<Ways>& ways) const {
    double least = kFar;
    std::size_t best = taken_.size();
    for (std::size_t i = 0; i < taken_.size(); ++i) {
        double sum = 0.0;
        for (const auto& w : ways) {
            sum = w.length[i] == kFar || sum == kFar ? kFar : sum + w.length[i];
        }
        if (sum < least) {
            least = sum;
            best = i;
        }
    }
    return best < taken_.size() ? std::vector<Vec3>{MiddleOf(best)} : std::vector<Vec3>{};
}

} // namespace spark3d::connect
