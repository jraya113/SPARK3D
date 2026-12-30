// Aluminum extrusions with T-slots and V-slots. The outer sizes and the slots are those that makers
// publish, because parts have to fit them. The hollows inside differ from maker to maker. Here they are
// drawn so that the area, and with it the weight, comes close to the published one.
#include "slot_profiles.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <iterator>
#include <numbers>
#include <string>
#include <tuple>
#include <utility>

namespace spark3d::generators::slots {

namespace {

using kernel::Vec2;
using Sizes = std::vector<ProfileSize>;

constexpr double kInch = 25.4;

/// The slot and the cell around it, in mm. A slot is as wide as `opening` through the lip, then
/// `inside` wide, and gets narrower towards the middle of the cell along webs of the thickness `web`.
struct Series {
    double cell;
    double opening;
    double mouth; // At the face of a V-slot, or 0
    double lip;
    double inside;
    double web;
    double depth;
    double bore;
    double corner; // Radius
    double hollow; // Side of the square hollows in the corners, or 0
};
constexpr std::array kSeries{
    Series{15, 3.3, 0, 1.1, 5.8, 1, 4.2, 3, 0.5, 0},                       // 15, slot 3
    Series{20, 5.2, 0, 1.8, 11.5, 1.5, 6.35, 4.3, 2, 0},                   // 20, slot 5
    Series{20, 6.2, 0, 1.8, 11.5, 1.5, 6.1, 5, 1.5, 0},                    // 20, slot 6
    Series{30, 6.2, 0, 2.5, 16.5, 1.8, 9.3, 6.8, 2, 3},                    // 30, slot 6
    Series{30, 8.2, 0, 2.2, 16.5, 1.5, 9.3, 7.3, 2, 3.2},                  // 30, slot 8
    Series{40, 8.2, 0, 4, 20, 2, 12.5, 6.8, 4, 5.5},                       // 40, slot 8
    Series{40, 10.2, 0, 3.5, 20.5, 1.8, 12.7, 10, 3, 5.8},                 // 40, slot 10
    Series{45, 10.2, 0, 4.5, 20.5, 2.2, 14.5, 10, 3, 7},                   // 45, slot 10
    Series{50, 10.2, 0, 4.5, 20.5, 2.5, 16.5, 12, 4, 8.5},                 // 50, slot 10
    Series{60, 10.2, 0, 4.5, 20.5, 3, 19, 14, 4, 13},                      // 60, slot 10
    Series{20, 6.25, 9.16, 1.8, 11, 1.5, 6.1, 4.2, 1.5, 0},                // V-slot
    Series{kInch, 0.256 * kInch, 0, 0.087 * kInch, 0.584 * kInch, 1.6, 7.4, 0.205 * kInch, 1, 0},                   // 1 in
    Series{1.5 * kInch, 0.32 * kInch, 0, 0.126 * kInch, 0.81 * kInch, 2.8, 11.2, 0.262 * kInch, 1, 0},              // 1.5 in
};
enum SeriesPlace { k15, k20s5, k20s6, k30s6, k30s8, k40s8, k40s10, k45, k50, k60, kV20, kInch10, kInch15 };

enum class Form { Full, L, C };

struct Layout {
    SeriesPlace series;
    int across; // Cells
    int up;
    Form form = Form::Full;
    unsigned closed = 0; // Sides without a slot: 1 below, 2 at the right, 4 above, 8 at the left
};

const std::vector<Layout>& TSlotLayouts() {
    static const auto kAll = []() {
        std::vector<Layout> all{{k15, 1, 1}};
        const auto add = [&](SeriesPlace series, std::initializer_list<std::pair<int, int>> cells) {
            for (const auto& [across, up] : cells) {
                all.push_back({series, across, up});
            }
        };
        add(k20s5, {{1, 1}, {1, 2}, {1, 3}, {1, 4}, {2, 2}});
        add(k20s6, {{1, 1}, {1, 2}, {1, 3}, {1, 4}, {2, 2}, {2, 4}});
        add(k30s6, {{1, 1}, {1, 2}, {2, 2}});
        add(k30s8, {{1, 1}, {1, 2}, {1, 3}, {1, 4}, {2, 2}, {2, 3}, {2, 4}});
        add(k40s8, {{1, 1}, {1, 2}, {1, 3}, {1, 4}, {2, 2}, {2, 3}, {2, 4}, {3, 3}});
        add(k40s10, {{1, 1}, {1, 2}, {1, 3}, {1, 4}, {2, 2}, {2, 3}, {2, 4}});
        add(k45, {{1, 1}, {1, 2}, {1, 4}, {2, 2}, {2, 4}});
        add(k50, {{1, 1}, {1, 2}, {1, 3}, {2, 2}, {2, 4}});
        add(k60, {{1, 1}});
        for (const auto series : {k20s6, k30s8, k40s10, k45}) {
            all.push_back({series, 2, 2, Form::L});
        }
        for (const auto series : {k20s5, k20s6, k30s6, k30s8, k40s8, k40s10, k45}) {
            for (const unsigned closed : {1U, 3U, 5U, 7U}) {
                all.push_back({series, 1, 1, Form::Full, closed});
            }
        }
        return all;
    }();
    return kAll;
}
const std::vector<Layout>& VSlotLayouts() {
    static const std::vector<Layout> kAll{{kV20, 1, 1}, {kV20, 1, 2}, {kV20, 1, 3}, {kV20, 1, 4}, {kV20, 2, 2},
                                          {kV20, 2, 4, Form::C}};
    return kAll;
}
const std::vector<Layout>& TSlotUsLayouts() {
    static const std::vector<Layout> kAll{
        {kInch10, 1, 1}, {kInch10, 1, 2}, {kInch10, 1, 3}, {kInch10, 1, 4}, {kInch10, 2, 2}, {kInch10, 2, 4},
        {kInch15, 1, 1}, {kInch15, 1, 2}, {kInch15, 1, 3}, {kInch15, 2, 2}, {kInch15, 2, 4},
        {kInch10, 1, 1, Form::Full, 1}, {kInch10, 1, 1, Form::Full, 3}, {kInch10, 1, 1, Form::Full, 5}, {kInch10, 1, 1, Form::Full, 7},
        {kInch15, 1, 1, Form::Full, 1}, {kInch15, 1, 1, Form::Full, 3}, {kInch15, 1, 1, Form::Full, 5}, {kInch15, 1, 1, Form::Full, 7}};
    return kAll;
}

bool IsFilled(const Layout& l, int x, int y) {
    if (x < 0 || y < 0 || x >= l.across || y >= l.up) {
        return false;
    }
    switch (l.form) {
    case Form::Full: break;
    case Form::L: return x == 0 || y == 0;
    case Form::C: return x == 0 || y == 0 || y == l.up - 1;
    }
    return true;
}

Vec2 Along(const Vec2& from, const Vec2& direction, double by) {
    return {from.u + direction.u * by, from.v + direction.v * by};
}

/// The measures of a slot that follow from the others.
struct Slot {
    double half;     // Of its width inside
    double shoulder; // How deep it is where it starts to get narrower
    double floor;    // Half its width at the floor
};
Slot SlotOf(const Series& s) {
    const double half = 0.5 * s.inside;
    const double shoulder = 0.5 * s.cell - half - s.web / std::numbers::sqrt2;
    return {half, shoulder, half - (s.depth - shoulder)};
}

/// The slot in one side of a cell. `middle` is that of the side, `right` goes along it and `in` into it.
void AddSlot(Section& out, const Series& s, const Vec2& middle, const Vec2& right, const Vec2& in, bool isClosed) {
    const Slot slot = SlotOf(s);
    const double open = 0.5 * s.opening;
    const auto at = [&](double along, double deep) { return Corner{Along(Along(middle, right, along), in, deep), 0.0}; };
    const std::array<Vec2, 3> side{{{slot.half, s.lip}, {slot.half, slot.shoulder}, {slot.floor, s.depth}}};
    if (isClosed) {
        std::vector<Corner> hollow;
        std::transform(side.begin(), side.end(), std::back_inserter(hollow), [&](const Vec2& p) { return at(p.u, p.v); });
        std::transform(side.rbegin(), side.rend(), std::back_inserter(hollow), [&](const Vec2& p) { return at(-p.u, p.v); });
        out.hollows.push_back(std::move(hollow));
        return;
    }
    std::vector<Vec2> half; // From the face to the floor
    if (s.mouth > 0.0) {
        half.push_back({0.5 * s.mouth, 0.0});
        half.push_back({open, 0.5 * s.mouth - open}); // At 45 degrees
    } else {
        half.push_back({open, 0.0});
    }
    half.push_back({open, s.lip});
    half.insert(half.end(), side.begin(), side.end());
    std::transform(half.begin(), half.end(), std::back_inserter(out.outer), [&](const Vec2& p) { return at(-p.u, p.v); });
    std::transform(half.rbegin(), half.rend(), std::back_inserter(out.outer), [&](const Vec2& p) { return at(p.u, p.v); });
}

/// The hollow between two cells, around the middle of their common side. Where hollows meet between three or
/// four cells, webs lie between them and they end in a tip. `meets` says this for the end on the right and for the one on the left.
void AddHollow(Section& out, const Series& s, const Vec2& middle, const Vec2& right, const std::array<bool, 2>& meets) {
    const Slot slot = SlotOf(s);
    const Vec2 up{-right.v, right.u};
    const double end = 0.5 * s.cell - s.lip;
    const double thin = 0.5 * s.cell - slot.half - s.lip; // Leaves a wall to the slots at the ends
    const double bend = slot.half + (slot.shoulder - thin);
    const std::array<Vec2, 4> quarter{{{end, thin}, {bend, thin}, {slot.floor, s.depth}, {0.0, 0.0}}};
    const Vec2 tip{0.5 * s.cell - s.web / std::numbers::sqrt2 - 0.5 * s.web, 0.5 * s.web};
    std::vector<Corner> hollow;
    const auto add = [&](std::size_t i, double x, double y) {
        const bool isTip = meets[x > 0.0 ? 0 : 1];
        if (isTip && i == 1) {
            return;
        }
        const Vec2& p = isTip && i == 0 ? tip : quarter[i];
        hollow.push_back({Along(Along(middle, right, x * p.u), up, y * p.v), 0.0});
    };
    for (const auto& [i, x, y] : {std::tuple<std::size_t, double, double>{0, 1, -1}, {0, 1, 1}, {1, 1, 1}, {2, 1, 1}, {2, -1, 1}, {1, -1, 1},
                                  {0, -1, 1}, {0, -1, -1}, {1, -1, -1}, {2, -1, -1}, {2, 1, -1}, {1, 1, -1}}) {
        add(i, x, y);
    }
    out.hollows.push_back(std::move(hollow));
}

void AddCornerHollow(Section& out, const Series& s, const Vec2& corner, const Vec2& in, const Vec2& alsoIn) {
    const double middle = 0.25 * (s.cell - s.inside);
    const double half = 0.5 * s.hollow;
    const Vec2 at = Along(Along(corner, in, middle), alsoIn, middle);
    out.hollows.push_back({{{at.u - half, at.v - half}, 0}, {{at.u + half, at.v - half}, 0},
                           {{at.u + half, at.v + half}, 0}, {{at.u - half, at.v + half}, 0}});
}

/// Follows the outside of the filled cells, which lie at the left.
void Outside(Section& out, const Series& s, const Layout& l, const Vec2& origin) {
    constexpr std::array<std::pair<int, int>, 4> kSteps{{{1, 0}, {0, 1}, {-1, 0}, {0, -1}}};
    int x = 0; // The corner of the grid
    int y = 0;
    std::size_t way = 0;
    const auto isFilled = [&](std::size_t direction, bool left) { // The cell beside the next step
        const auto [dx, dy] = kSteps[direction];
        const auto [nx, ny] = kSteps[(direction + 1) % 4];
        const int side = left ? 0 : -1;
        return IsFilled(l, x + std::min(0, dx) + std::min(0, nx) + side * nx, y + std::min(0, dy) + std::min(0, ny) + side * ny);
    };
    do {
        const Vec2 right{static_cast<double>(kSteps[way].first), static_cast<double>(kSteps[way].second)};
        const Vec2 in{-right.v, right.u};
        const Vec2 from{origin.u + x * s.cell, origin.v + y * s.cell};
        AddSlot(out, s, Along(from, right, 0.5 * s.cell), right, in, (l.closed & (1U << way)) != 0);
        x += kSteps[way].first;
        y += kSteps[way].second;
        const Vec2 corner = Along(from, right, s.cell);
        const std::size_t left = (way + 1) % 4;
        if (!isFilled(way, true)) { // The outside turns to the left, around a corner that sticks out
            out.outer.push_back({corner, s.corner});
            if (s.hollow > 0.0) {
                AddCornerHollow(out, s, corner, in, {-right.u, -right.v});
            }
            way = left;
        } else if (isFilled(way, false)) {
            out.outer.push_back({corner, 0.0});
            way = (way + 3) % 4;
        }
    } while (x != 0 || y != 0);
}

std::string Number(double value) {
    std::string text = std::to_string(value);
    text.erase(text.find_last_not_of('0') + 1);
    return text.back() == '.' ? text.substr(0, text.size() - 1) : text;
}

std::string NameOf(const Layout& l) {
    const Series& s = kSeries[static_cast<std::size_t>(l.series)];
    const bool inch = l.series == kInch10 || l.series == kInch15;
    const double unit = inch ? kInch : 1.0;
    const std::string x = inch ? " x " : "x";
    const auto cells = [&](int count) { return Number(count * s.cell / unit); };
    std::string name = l.series == kV20 ? "V-slot " : "T-slot ";
    name += l.form == Form::C ? "C-beam " : l.form == Form::L ? "L " : "";
    name += cells(l.across) + x + cells(l.up) + (l.form == Form::L ? x + cells(1) : "") + (inch ? " in" : "");
    if (l.series != kV20 && !inch) {
        name += ", slot " + Number(std::floor(s.opening));
    }
    switch (l.closed) {
    case 1: return name + ", 1 side closed";
    case 3: return name + ", 2 sides closed at a corner";
    case 5: return name + ", 2 opposite sides closed";
    case 7: return name + ", 3 sides closed";
    default: return name;
    }
}

/// `list` says in which of the lists the layout is, so that SectionOf finds it again.
Sizes SizesOf(const std::vector<Layout>& layouts, int list) {
    Sizes out;
    for (std::size_t i = 0; i < layouts.size(); ++i) {
        const auto& l = layouts[i];
        const double cell = kSeries[static_cast<std::size_t>(l.series)].cell;
        out.push_back({NameOf(l), l.up * cell, l.across * cell, 0.0, 0.0, 0.0, 0.0, list * 1000 + static_cast<int>(i)});
    }
    return out;
}

} // namespace

Section SectionOf(const ProfileSize& size) {
    const auto& layouts = size.layout < 1000 ? TSlotLayouts() : size.layout < 2000 ? VSlotLayouts() : TSlotUsLayouts();
    const auto place = static_cast<std::size_t>(std::max(0, size.layout) % 1000);
    const Layout l = place < layouts.size() ? layouts[place] : Layout{k20s6, 1, 1};
    const Series& s = kSeries[static_cast<std::size_t>(l.series)];
    const Vec2 origin{-0.5 * l.across * s.cell, -0.5 * l.up * s.cell};
    Section out;
    out.boreRadius = 0.5 * s.bore;
    Outside(out, s, l, origin);
    for (int x = 0; x < l.across; ++x) {
        for (int y = 0; y < l.up; ++y) {
            if (!IsFilled(l, x, y)) {
                continue;
            }
            const Vec2 middle{origin.u + (x + 0.5) * s.cell, origin.v + (y + 0.5) * s.cell};
            out.bores.push_back(middle);
            if (IsFilled(l, x + 1, y)) {
                AddHollow(out, s, Along(middle, {1.0, 0.0}, 0.5 * s.cell), {0.0, 1.0},
                          {IsFilled(l, x, y + 1) || IsFilled(l, x + 1, y + 1), IsFilled(l, x, y - 1) || IsFilled(l, x + 1, y - 1)});
            }
            if (IsFilled(l, x, y + 1)) {
                AddHollow(out, s, Along(middle, {0.0, 1.0}, 0.5 * s.cell), {1.0, 0.0},
                          {IsFilled(l, x + 1, y) || IsFilled(l, x + 1, y + 1), IsFilled(l, x - 1, y) || IsFilled(l, x - 1, y + 1)});
            }
        }
    }
    return out;
}

const Sizes& TSlotSizes() {
    static const Sizes kSizes = SizesOf(TSlotLayouts(), 0);
    return kSizes;
}
const Sizes& VSlotSizes() {
    static const Sizes kSizes = SizesOf(VSlotLayouts(), 1);
    return kSizes;
}
const Sizes& TSlotUsSizes() {
    static const Sizes kSizes = SizesOf(TSlotUsLayouts(), 2);
    return kSizes;
}

} // namespace spark3d::generators::slots
