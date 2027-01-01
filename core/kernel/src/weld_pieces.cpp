// The pieces of welds that are not made all along. See weld_seam.hpp.
#include "weld_seam.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

namespace spark3d::kernel::weld {

namespace {

/// Splits a chain where it has a sharp corner.
std::vector<Chain> SmoothRuns(const Chain& chain) {
    std::vector<Seam> seams = chain.seams;
    bool isClosed = chain.isClosed;
    if (isClosed) {
        for (std::size_t i = 0; i < seams.size(); ++i) {
            if (!GoesOn(seams[(i + seams.size() - 1) % seams.size()], seams[i])) {
                std::rotate(seams.begin(), seams.begin() + static_cast<std::ptrdiff_t>(i), seams.end());
                isClosed = false;
                break;
            }
        }
    }
    std::vector<Chain> out{{{seams.front()}, isClosed}};
    for (std::size_t i = 1; i < seams.size(); ++i) {
        if (!GoesOn(seams[i - 1], seams[i])) {
            out.push_back({{}, false});
        }
        out.back().seams.push_back(seams[i]);
    }
    return out;
}

/// Where the pieces are on a run of this length.
std::vector<std::pair<double, double>> PlacesOn(double length, const WeldSpans& spans, bool isBack) {
    if (spans.pitch <= 0.0) {
        const double each = std::min(spans.each, length);
        return {{0.5 * (length - each), 0.5 * (length + each)}};
    }
    constexpr int kMost = 10000;
    int count = std::max(1, static_cast<int>(std::floor(std::min((length - spans.each) / spans.pitch, 1.0 * kMost) + 1.0e-6)) + 1);
    if (spans.count > 0) {
        count = std::min(count, spans.count);
    }
    const double begin = 0.5 * (length - spans.each - spans.pitch * (count - 1)) + (spans.staggered && isBack ? 0.5 * spans.pitch : 0.0);
    std::vector<std::pair<double, double>> places;
    for (int i = 0; i < count; ++i) {
        const double from = std::max(0.0, begin + spans.pitch * i);
        const double to = std::min(length, begin + spans.pitch * i + spans.each);
        if (to - from > 0.01) {
            places.emplace_back(from, to);
        }
    }
    return places;
}

Chain Cut(const Chain& run, double from, double to) {
    Chain out;
    double before = 0.0;
    for (const auto& seam : run.seams) {
        const double length = seam.Length();
        const double begin = std::max(from - before, 0.0);
        const double end = std::min(to - before, length);
        if (end - begin > kTouch) {
            Seam part = seam;
            part.from = begin > 0.0 ? seam.At(begin) : seam.from;
            part.to = end < length ? seam.At(end) : seam.to;
            out.seams.push_back(std::move(part));
        }
        before += length;
    }
    return out;
}

} // namespace

std::vector<Chain> PiecesOf(const Chain& chain, const WeldSpans& spans, bool isBack) {
    if (spans.each <= 0.0) {
        return {chain};
    }
    std::vector<Chain> out;
    for (const auto& run : SmoothRuns(chain)) {
        const double length = run.Length();
        for (const auto& [from, to] : PlacesOn(length, spans, isBack)) {
            out.push_back(to - from > length - kTouch ? run : Cut(run, from, to));
        }
    }
    return out;
}

} // namespace spark3d::kernel::weld
