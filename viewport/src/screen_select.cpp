#include "screen_select.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace spark3d::viewport::select {

namespace {

constexpr int kMostCorners = 8; // A triangle that three planes cut has six.

using Outline = std::array<Seen, kMostCorners>;

Seen Between(const Seen& a, const Seen& b, double t) {
    const auto mix = [t](double p, double q) { return p + t * (q - p); };
    return {mix(a.x, b.x), mix(a.y, b.y), mix(a.w, b.w), mix(a.front, b.front), mix(a.side, b.side),
            mix(a.side2, b.side2), mix(a.depth, b.depth)};
}

/// Keeps the part where `sign` times `value` is not negative. `closed` is an outline, and the rest a line or a point.
int Keep(const Outline& in, int count, bool closed, double Seen::* value, double sign, Outline& out) {
    int kept = 0;
    const auto add = [&](const Seen& corner) {
        if (kept < kMostCorners) {
            out[static_cast<std::size_t>(kept++)] = corner;
        }
    };
    const int lines = closed ? count : count - 1;
    if (count == 1 && sign * in[0].*value >= 0.0) {
        add(in[0]);
    }
    for (int i = 0; i < lines; ++i) {
        const Seen& a = in[static_cast<std::size_t>(i)];
        const Seen& b = in[static_cast<std::size_t>((i + 1) % count)];
        const double p = sign * a.*value;
        const double q = sign * b.*value;
        if (p >= 0.0) {
            add(a);
        }
        if ((p >= 0.0) != (q >= 0.0)) {
            add(Between(a, b, p / (p - q)));
        }
        if (!closed && q >= 0.0) {
            add(b);
        }
    }
    return kept;
}

/// Two planes of which one is enough leave a part that is not convex. It is looked at in two pieces.
int PiecesOf(const View& view) { return view.cutCount == 2 && view.either ? 2 : 1; }

/// What is drawn of a point, a line or a triangle, as far as it is in this piece.
int Drawn(const Seen* corners, int count, const View& view, int piece, Outline& out) {
    Outline all{};
    bool whole = piece == 0;
    for (int i = 0; i < count; ++i) {
        all[static_cast<std::size_t>(i)] = corners[i];
        whole = whole && corners[i].front >= 0.0 && corners[i].side >= 0.0 && (view.either || corners[i].side2 >= 0.0);
    }
    if (whole) {
        out = all;
        return count;
    }
    const bool closed = count > 2;
    int kept = count;
    const auto keep = [&](double Seen::* value, double sign) {
        if (kept > 0) {
            Outline rest{};
            kept = Keep(all, kept, closed && kept > 2, value, sign, rest);
            all = rest;
        }
    };
    if (view.perspective) {
        keep(&Seen::front, 1.0);
    }
    if (view.cutCount > 0) {
        keep(&Seen::side, piece == 0 ? 1.0 : -1.0); // The second piece is behind the first plane.
    }
    if (view.cutCount == 2 && (!view.either || piece == 1)) {
        keep(&Seen::side2, 1.0);
    }
    out = all;
    return kept;
}

} // namespace

Seen View::See(const std::array<double, 3>& point) const {
    const auto row = [&](std::size_t r) {
        return toClip[4 * r] * point[0] + toClip[4 * r + 1] * point[1] + toClip[4 * r + 2] * point[2] + toClip[4 * r + 3];
    };
    Seen seen;
    seen.x = row(0);
    seen.y = row(1);
    seen.w = row(3);
    seen.front = perspective ? row(2) + seen.w : 1.0;
    for (std::size_t i = 0; i < 3; ++i) {
        seen.depth += (point[i] - eye[i]) * forward[i];
    }
    for (int k = 0; k < cutCount; ++k) {
        const Cut& plane = cuts[static_cast<std::size_t>(k)];
        double side = 1.0e-9; // As much as a body may reach into the plane
        for (std::size_t i = 0; i < 3; ++i) {
            side += (point[i] - plane.origin[i]) * plane.normal[i];
        }
        (k == 0 ? seen.side : seen.side2) = side;
    }
    return seen;
}

bool View::Shows(const Seen& seen) const {
    const bool first = seen.side >= 0.0;
    const bool second = seen.side2 >= 0.0;
    return seen.front >= 0.0 && (either ? first || second : first && second);
}

ScreenPoint View::OnScreen(const Seen& seen) const {
    return {(seen.x / seen.w + 1.0) * halfWidth + left, (seen.y / seen.w + 1.0) * halfHeight + bottom};
}

bool Touches(const ScreenPoint* points, int count, const Window& window) {
    if (count <= 0) {
        return false;
    }
    double low[2] = {points[0].x, points[0].y};
    double high[2] = {points[0].x, points[0].y};
    for (int i = 1; i < count; ++i) {
        low[0] = std::min(low[0], points[i].x);
        low[1] = std::min(low[1], points[i].y);
        high[0] = std::max(high[0], points[i].x);
        high[1] = std::max(high[1], points[i].y);
    }
    if (high[0] < window.x0 || low[0] > window.x1 || high[1] < window.y0 || low[1] > window.y1) {
        return false;
    }
    // Two convex shapes are apart when a line along one of their sides has them on different sides.
    const std::array<ScreenPoint, 4> corners{{{window.x0, window.y0}, {window.x1, window.y0}, {window.x1, window.y1}, {window.x0, window.y1}}};
    const int lines = count > 2 ? count : count - 1;
    for (int i = 0; i < lines; ++i) {
        const ScreenPoint& a = points[i];
        const ScreenPoint& b = points[(i + 1) % count];
        const double across[2] = {b.y - a.y, a.x - b.x};
        if (across[0] == 0.0 && across[1] == 0.0) {
            continue;
        }
        const auto along = [&](const ScreenPoint& p) { return p.x * across[0] + p.y * across[1]; };
        double ownLow = along(points[0]);
        double ownHigh = ownLow;
        for (int k = 1; k < count; ++k) {
            ownLow = std::min(ownLow, along(points[k]));
            ownHigh = std::max(ownHigh, along(points[k]));
        }
        double otherLow = along(corners[0]);
        double otherHigh = otherLow;
        for (std::size_t k = 1; k < corners.size(); ++k) {
            otherLow = std::min(otherLow, along(corners[k]));
            otherHigh = std::max(otherHigh, along(corners[k]));
        }
        if (ownHigh < otherLow || otherHigh < ownLow) {
            return false;
        }
    }
    return true;
}

Fit FitOf(const Seen* corners, int count, const View& view, const Window& window, bool touching) {
    bool drawnAtAll = false;
    bool inside = true;
    for (int piece = 0; piece < PiecesOf(view); ++piece) {
        Outline drawn{};
        const int kept = Drawn(corners, count, view, piece, drawn);
        std::array<ScreenPoint, kMostCorners> points{};
        for (int i = 0; i < kept; ++i) {
            const auto at = static_cast<std::size_t>(i);
            points[at] = view.OnScreen(drawn[at]);
            inside = inside && window.Holds(points[at]);
        }
        if (touching && Touches(points.data(), kept, window)) {
            return Fit::In;
        }
        drawnAtAll = drawnAtAll || kept > 0;
    }
    if (!drawnAtAll) {
        return Fit::Gone;
    }
    return inside ? Fit::In : Fit::Out;
}

std::optional<Beside> BesideLine(const Seen& from, const Seen& to, const View& view, double x, double y) {
    const std::array<Seen, 2> ends{from, to};
    std::optional<Beside> best;
    for (int piece = 0; piece < PiecesOf(view); ++piece) {
        Outline drawn{};
        if (Drawn(ends.data(), 2, view, piece, drawn) < 2) {
            continue;
        }
        const ScreenPoint a = view.OnScreen(drawn[0]);
        const ScreenPoint b = view.OnScreen(drawn[1]);
        const double length = (b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y);
        // A line that is seen from its end is everywhere under the point, so its nearer end counts.
        const double t = length > 1.0e-12 ? std::clamp(((x - a.x) * (b.x - a.x) + (y - a.y) * (b.y - a.y)) / length, 0.0, 1.0)
                                          : drawn[0].depth <= drawn[1].depth ? 0.0 : 1.0;
        // In perspective a step on the screen is a longer step in the model the farther away it is.
        const double nearEnd = (1.0 - t) / drawn[0].w;
        const double farEnd = t / drawn[1].w;
        Beside result;
        result.distance = std::hypot(a.x + t * (b.x - a.x) - x, a.y + t * (b.y - a.y) - y);
        result.depth = (nearEnd * drawn[0].depth + farEnd * drawn[1].depth) / (nearEnd + farEnd);
        if (!best || result.distance < best->distance) {
            best = result;
        }
    }
    return best;
}

void SortByDepth(std::vector<Found>& found) {
    constexpr double kSlack = 0.002; // Of the distance to the eye, as for edges that a face covers
    std::stable_sort(found.begin(), found.end(), [](const Found& a, const Found& b) { return a.depth < b.depth; });
    for (auto first = found.begin(); first != found.end();) {
        const double reach = first->depth + kSlack * std::abs(first->depth);
        const auto last = std::find_if(first, found.end(), [reach](const Found& other) { return other.depth > reach; });
        std::stable_sort(first, last, [](const Found& a, const Found& b) { return a.size < b.size; });
        first = last;
    }
}

} // namespace spark3d::viewport::select
