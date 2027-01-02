#include "round_solid_parts.hpp"

#include <Geom_Circle.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <map>
#include <numbers>
#include <optional>
#include <utility>
#include <vector>

// The closed outlines of each region, and how they lie on its surface.
namespace spark3d::kernel::round_solid {

void RoundBuilder::FindLoops() {
    loopsOf_.assign(bad_.size(), {});
    std::vector<char> used(mesh_.twins.size(), 0);
    for (Index first = 0; first < mesh_.twins.size(); ++first) {
        if (used[first] != 0 || !OnOutline(first)) {
            continue;
        }
        const auto firstHalf = [&](Index half) {
            const auto& [run, forward] = runOf_[half];
            return forward ? runs_[run].halves.front() : mesh_.twins[runs_[run].halves.back()];
        };
        const auto lastHalf = [&](Index half) {
            const auto& [run, forward] = runOf_[half];
            return forward ? runs_[run].halves.back() : mesh_.twins[runs_[run].halves.front()];
        };
        Loop loop;
        std::map<Index, std::size_t> places;
        auto& loops = loopsOf_[regions_.regionOf[first / 3]];
        const Index start = firstHalf(first);
        Index half = start;
        do {
            // An outline that touches itself becomes several, which each pass a corner only once.
            const Index corner = mesh_.From(half);
            if (const auto seen = places.find(corner); seen != places.end()) {
                const std::size_t from = seen->second;
                loops.emplace_back(loop.begin() + static_cast<std::ptrdiff_t>(from), loop.end());
                loop.resize(from);
                std::erase_if(places, [from](const auto& place) { return place.second >= from; });
            }
            places[corner] = loop.size();
            const auto [run, forward] = runOf_[half];
            loop.push_back({run, forward});
            for (const Index part : runs_[run].halves) {
                used[forward ? part : mesh_.twins[part]] = 1;
            }
            half = Following(lastHalf(half));
        } while (half != start);
        loops.push_back(std::move(loop));
    }
}

void RoundBuilder::Reverse(Loop& loop) {
    std::reverse(loop.begin(), loop.end());
    for (auto& step : loop) {
        step.forward = !step.forward;
    }
}

std::vector<Index> RoundBuilder::CornersOf(const Loop& loop) const {
    std::vector<Index> corners;
    for (const auto& [run, forward] : loop) {
        const auto& halves = runs_[run].halves;
        for (std::size_t i = 0; i < halves.size(); ++i) {
            corners.push_back(forward ? mesh_.From(halves[i]) : mesh_.To(halves[halves.size() - 1 - i]));
        }
    }
    corners.push_back(corners.front());
    return corners;
}

std::optional<Layout> RoundBuilder::Plan(std::size_t round) {
    const RoundRegion& region = regions_.rounds[round];
    Layout layout;
    layout.loops = loopsOf_[flatCount_ + round];
    if (region.inward) {
        std::for_each(layout.loops.begin(), layout.loops.end(), Reverse);
    }
    std::vector<gp_Ax3> places{region.surface.place};
    if (region.surface.kind == Kind::Sphere) {
        // A ball can be laid out around any axis. Good ones have a circle around them.
        const gp_Pnt middle = region.surface.place.Location();
        places.clear();
        const auto add = [&](const gp_Vec& axis) {
            const gp_Dir z(axis);
            const gp_Dir x = std::abs(z.X()) < 0.9 ? gp_Dir(1, 0, 0) : gp_Dir(0, 1, 0);
            places.emplace_back(middle, z, gp_Dir(gp_Vec(x) - gp_Vec(z) * z.Dot(x)));
        };
        for (const auto& loop : layout.loops) {
            if (const auto circle = Handle(Geom_Circle)::DownCast(runs_[loop.front().run].curve); !circle.IsNull() && loop.size() == 1) {
                gp_Vec axis(circle->Position().Direction());
                add(axis.X() + axis.Y() + axis.Z() < 0.0 ? -axis : axis);
            }
        }
        for (const auto& axis : {gp_Vec(0, 0, 1), gp_Vec(1, 0, 0), gp_Vec(0, 1, 0), gp_Vec(1, 1, 0), gp_Vec(1, -1, 0), gp_Vec(1, 0, 1),
                                 gp_Vec(1, 0, -1), gp_Vec(0, 1, 1), gp_Vec(0, 1, -1), gp_Vec(1, 1, 1), gp_Vec(-1, 1, 1),
                                 gp_Vec(1, -1, 1), gp_Vec(1, 1, -1)}) {
            add(axis);
        }
    }
    for (const auto& place : places) {
        layout.surface = region.surface;
        layout.surface.place = place;
        if (Arrange(layout, static_cast<Index>(flatCount_ + round))) {
            return layout;
        }
    }
    return std::nullopt;
}

std::optional<std::vector<double>> RoundBuilder::PolesIn(const Layout& layout, Index region) const {
    const RoundSurface& surface = layout.surface;
    std::vector<std::pair<double, gp_Pnt>> candidates;
    const gp_Vec axis(surface.place.Direction());
    if (surface.kind == Kind::Sphere) {
        candidates = {{-std::numbers::pi / 2.0, surface.place.Location().Translated(axis * -surface.radius)},
                      {std::numbers::pi / 2.0, surface.place.Location().Translated(axis * surface.radius)}};
    } else if (surface.kind == Kind::Cone) {
        candidates = {{-surface.radius / std::sin(surface.second),
                       surface.place.Location().Translated(axis * (-surface.radius / std::tan(surface.second)))}};
    }
    std::vector<double> inside;
    for (const auto& [v, pole] : candidates) {
        for (const auto& loop : layout.loops) {
            const auto corners = CornersOf(loop);
            for (std::size_t i = 0; i + 1 < corners.size(); ++i) {
                const double least = surface.kind == Kind::Sphere ? 0.1 * surface.radius : 4.0 * tolerance_;
                const gp_Vec side(points_[corners[i]], points_[corners[i + 1]]);
                const gp_Vec to(points_[corners[i]], pole);
                const double along = std::clamp(to.Dot(side) / std::max(side.SquareMagnitude(), 1.0e-30), 0.0, 1.0);
                if ((to - side * along).Magnitude() < least) {
                    return std::nullopt;
                }
            }
        }
        for (Index t = 0; t < mesh_.corners.size(); ++t) {
            if (regions_.regionOf[t] != region) {
                continue;
            }
            const auto& [a, b, c] = mesh_.corners[t];
            bool hit = false;
            if (surface.kind == Kind::Cone) {
                hit = std::min({pole.Distance(points_[a]), pole.Distance(points_[b]), pole.Distance(points_[c])}) <=
                      4.0 * tolerance_;
            } else {
                const gp_Pnt middle = surface.place.Location();
                const gp_Vec ray(middle, pole);
                const gp_Vec x(middle, points_[a]);
                const gp_Vec y(middle, points_[b]);
                const gp_Vec z(middle, points_[c]);
                const double all = x.DotCross(y, z);
                const double slack = -1.0e-9 * std::abs(all);
                const double side = all < 0.0 ? -1.0 : 1.0;
                hit = side * ray.DotCross(y, z) >= slack && side * x.DotCross(ray, z) >= slack && side * x.DotCross(y, ray) >= slack;
            }
            if (hit) {
                inside.push_back(v);
                break;
            }
        }
    }
    return inside;
}

/// Lays the loops of a round face flat
class LoopArranging {
public:
    LoopArranging(RoundBuilder& builder, Layout& layout, Index region) : builder_(builder), layout_(layout), region_(region) {}

    bool Run();

private:
    struct Turns {
        std::vector<Index> corners;
        std::array<std::vector<double>, 2> at; // Both coordinates, without jumps
        std::array<int, 2> turns{0, 0};
    };

    std::optional<bool> MeasureTurns();
    void CollectSeams();

    RoundBuilder& builder_;
    Layout& layout_;
    Index region_;
    const RoundSurface* surface_ = nullptr;
    std::optional<std::vector<double>> poles_;
    std::vector<Turns> all_;
    std::size_t k_ = 0;
    std::vector<std::pair<double, double>> places_;
};

bool LoopArranging::Run() {
    surface_ = &layout_.surface;
    poles_ = builder_.PolesIn(layout_, region_);
    if (!poles_) {
        return false;
    }
    if (auto early = MeasureTurns()) {
        return std::move(*early);
    }

    CollectSeams();
    for (const auto& [steepness, seam] : places_) {
        const auto crossings = [&](const Turns& t) {
            int count = 0;
            for (std::size_t i = 0; i + 1 < t.at[k_].size(); ++i) {
                const double from = t.at[k_][i] - Unwrapped(seam, t.at[k_][i]);
                const double to = t.at[k_][i + 1] - t.at[k_][i] + from;
                count += (from <= 0.0) != (to <= 0.0) ? 1 : 0;
            }
            return count;
        };
        bool free = true;
        for (const auto& t : all_) {
            free = free && crossings(t) == (t.turns[k_] == 0 ? 0 : 1);
        }
        if (!free) {
            continue;
        }
        layout_.seam = seam;
        bool met = true;
        for (auto& end : layout_.ends) {
            met = met && (!end.loop || builder_.MeetLoop(layout_, end));
        }
        if (met) {
            for (const auto& end : layout_.ends) {
                if (end.at) {
                    builder_.runs_[end.run].breaks.push_back(*end.at);
                }
            }
            return true;
        }
    }
    return false;
}

std::optional<bool> LoopArranging::MeasureTurns() {
    for (const auto& loop : layout_.loops) {
        Turns t;
        t.corners = builder_.CornersOf(loop);
        for (const Index p : t.corners) {
            const auto [u, v] = surface_->Coordinates(builder_.points_[p]);
            t.at[0].push_back(surface_->Turns(0) && !t.at[0].empty() ? Unwrapped(u, t.at[0].back()) : u);
            t.at[1].push_back(surface_->Turns(1) && !t.at[1].empty() ? Unwrapped(v, t.at[1].back()) : v);
        }
        for (std::size_t k = 0; k < 2; ++k) {
            t.turns[k] = !surface_->Turns(k) ? 0 : static_cast<int>(std::lround((t.at[k].back() - t.at[k].front()) / kTurn));
        }
        all_.push_back(std::move(t));
    }
    const auto turning = [this](std::size_t k) {
        return std::count_if(all_.begin(), all_.end(), [k](const Turns& t) { return t.turns[k] != 0; });
    };
    layout_.full = all_.empty() && (surface_->kind == Kind::Sphere || surface_->kind == Kind::Torus);
    if (layout_.full) {
        return true;
    }
    if (all_.empty() || (turning(0) > 0 && turning(1) > 0)) {
        return false;
    }
    k_ = turning(1) > 0 ? 1 : 0;
    layout_.around = static_cast<int>(k_);
    const auto ends = static_cast<std::size_t>(turning(k_)) + poles_->size();
    layout_.hasSeam = ends > 0;
    if (!layout_.hasSeam) {
        return true;
    }
    if (ends != 2) {
        return false;
    }
    std::array<bool, 2> filled{false, false};
    for (std::size_t i = 0; i < all_.size(); ++i) {
        if (all_[i].turns[k_] == 0) {
            continue;
        }
        const std::size_t end = all_[i].turns[k_] == 1 ? 0 : 1;
        if (std::abs(all_[i].turns[k_]) != 1 || filled[end]) {
            return false;
        }
        filled[end] = true;
        layout_.ends[end].loop = i;
    }
    for (const double pole : *poles_) {
        const std::size_t end = pole < 0.0 ? 0 : 1; // The lower one belongs to the loop that turns forward.
        if (filled[end]) {
            return false;
        }
        filled[end] = true;
        layout_.ends[end] = {};
        layout_.ends[end].pole = pole;
    }
    return std::nullopt;
}

void LoopArranging::CollectSeams() {
    // A place for the seam: at a corner that is there anyway, or else at an even angle
    std::vector<double> tries;
    for (const auto& end : layout_.ends) {
        if (end.loop) {
            for (const auto& [run, forward] : layout_.loops[*end.loop]) {
                if (!builder_.runs_[run].closed) {
                    const auto at = surface_->Coordinates(builder_.points_[builder_.mesh_.From(builder_.runs_[run].halves.front())]);
                    tries.push_back(k_ == 0 ? at.first : at.second);
                }
            }
        }
    }
    for (int i = 0; i < 72; ++i) {
        tries.push_back(i * kTurn / 72.0);
    }
    // A seam that only touches a hole, or leaves an outline at a small angle, seems to cross it. So the
    // places with the most room come first.
    for (const double seam : tries) {
        double steepest = 1.0;
        for (const auto& t : all_) {
            steepest = std::max(steepest, builder_.SteepnessAt(t.corners, t.at[k_], t.turns[k_] != 0, k_, seam, (*surface_)));
        }
        places_.emplace_back(std::round(steepest * 10.0), seam);
    }
    std::stable_sort(places_.begin(), places_.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
}

bool RoundBuilder::Arrange(Layout& layout, Index region) {
    return LoopArranging(*this, layout, region).Run();
}

double RoundBuilder::SteepnessAt(const std::vector<Index>& corners, const std::vector<double>& at, bool meets, std::size_t k, double seam,
                                 const RoundSurface& surface) const {
    constexpr double kRoom = 0.03;
    constexpr double kMost = 1.0e6;
    double steepest = 1.0;
    for (std::size_t i = 0; i + 1 < at.size(); ++i) {
        const double from = at[i] - Unwrapped(seam, at[i]);
        const double to = at[i + 1] - at[i] + from;
        if (std::min(from, to) > kRoom || std::max(from, to) < -kRoom) {
            continue;
        }
        if (!meets) {
            return kMost;
        }
        const gp_Pnt a = points_[corners[i]];
        const gp_Pnt b = points_[corners[i + 1]];
        const double away = gp_Vec(surface.place.Location(), a).Crossed(gp_Vec(surface.place.Direction())).Magnitude();
        const double around = std::abs(to - from) * (k == 0 ? away : surface.second);
        steepest = std::max(steepest, std::min(kMost, a.Distance(b) / std::max(around, 1.0e-12)));
    }
    return steepest;
}

bool RoundBuilder::MeetLoop(const Layout& layout, Layout::End& end) const {
    const auto from = [&](const gp_Pnt& p) {
        const auto at = layout.surface.Coordinates(p);
        const double value = layout.around == 0 ? at.first : at.second;
        return value - Unwrapped(layout.seam, value);
    };
    end.at.reset();
    end.corner = kNone;
    for (const auto& [index, forward] : layout.loops[*end.loop]) {
        const auto& run = runs_[index];
        if (!run.closed) {
            const Index corner = mesh_.From((forward ? run.halves.front() : mesh_.twins[run.halves.back()]));
            // A cone can have its place at its tip, so the distance around it follows from the corner.
            const gp_Vec to(layout.surface.place.Location(), points_[corner]);
            const double away = layout.around == 0 ? to.Crossed(gp_Vec(layout.surface.place.Direction())).Magnitude() : layout.surface.radius;
            if (std::abs(from(points_[corner])) * away < tolerance_) {
                end.corner = corner;
                return true;
            }
        }
    }
    for (const auto& [index, forward] : layout.loops[*end.loop]) {
        const auto& run = runs_[index];
        const std::size_t count = 8 * run.halves.size() + 8;
        const auto place = [&](std::size_t i) {
            return run.first + (run.last - run.first) * static_cast<double>(i) / static_cast<double>(count);
        };
        for (std::size_t i = 0; i < count; ++i) {
            double low = place(i);
            double high = place(i + 1);
            double atLow = from(run.curve->Value(low));
            const double atHigh = from(run.curve->Value(high));
            if ((atLow <= 0.0) == (atHigh <= 0.0) || std::abs(atHigh - atLow) > 2.0) {
                continue;
            }
            for (int round = 0; round < 60; ++round) {
                const double middle = 0.5 * (low + high);
                const double at = from(run.curve->Value(middle));
                ((at <= 0.0) == (atLow <= 0.0) ? low : high) = middle;
                atLow = low == middle ? at : atLow;
            }
            end.run = index;
            end.at = 0.5 * (low + high);
            const gp_Pnt p = run.curve->Value(*end.at);
            // Too short a piece beside a corner would only make trouble.
            return run.closed || (p.Distance(run.curve->Value(run.first)) > 20.0 * tolerance_ &&
                                  p.Distance(run.curve->Value(run.last)) > 20.0 * tolerance_);
        }
    }
    return false;
}

} // namespace spark3d::kernel::round_solid
