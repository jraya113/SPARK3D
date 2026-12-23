// Lines that notes, balloons and symbols stick to
#include "spark3d/drawing/drawing.hpp"

#include "vec.hpp"

#include <algorithm>
#include <utility>

namespace spark3d::drawing {

using namespace detail;

namespace {

template <typename SheetType>
auto FindIn(SheetType& sheet, int id) -> decltype(&sheet.magnets.front()) {
    const auto it = std::find_if(sheet.magnets.begin(), sheet.magnets.end(), [id](const MagneticLine& each) { return each.id == id; });
    return it == sheet.magnets.end() ? nullptr : &*it;
}

/// The place of a note or a symbol, or null.
Vec2* PlaceOf(Sheet& sheet, int item) {
    if (auto* note = FindNote(sheet, item)) {
        return &note->at;
    }
    auto* symbol = FindSymbol(sheet, item);
    return symbol ? &symbol->at : nullptr;
}

/// How far along the line the closest place is, from 0 to 1.
double Along(const MagneticLine& line, const Vec2& at) {
    const Vec2 way = Sub(line.to, line.from);
    const double square = Dot(way, way);
    return square < 1.0e-12 ? 0.0 : std::clamp(Dot(Sub(at, line.from), way) / square, 0.0, 1.0);
}

Vec2 PlaceAt(const MagneticLine& line, double along) { return Add(line.from, Mul(Sub(line.to, line.from), along)); }

} // namespace

const MagneticLine* FindMagnet(const Sheet& sheet, int id) { return FindIn(sheet, id); }
MagneticLine* FindMagnet(Sheet& sheet, int id) { return FindIn(sheet, id); }

int AddMagnet(Drawing& drawing, Sheet& sheet, MagneticLine line) {
    line.id = drawing.nextId++;
    sheet.magnets.push_back(std::move(line));
    return sheet.magnets.back().id;
}

int MagnetAt(const Sheet& sheet, const Vec2& at, double reach) {
    int best = 0;
    double closest = reach;
    for (const auto& line : sheet.magnets) {
        if (const double distance = Distance(at, PlaceAt(line, Along(line, at))); distance < closest) {
            closest = distance;
            best = line.id;
        }
    }
    return best;
}

void StickTo(Sheet& sheet, int item, int magnet) {
    for (auto& line : sheet.magnets) {
        std::erase(line.items, item);
    }
    if (auto* line = FindMagnet(sheet, magnet); line && PlaceOf(sheet, item)) {
        line->items.push_back(item);
    }
    PutOnMagnets(sheet);
}

void PutOnMagnets(Sheet& sheet) {
    for (const auto& line : sheet.magnets) {
        std::vector<std::pair<double, Vec2*>> places;
        for (const int item : line.items) {
            if (Vec2* at = PlaceOf(sheet, item)) {
                places.emplace_back(Along(line, *at), at);
            }
        }
        std::stable_sort(places.begin(), places.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (std::size_t i = 0; i < places.size(); ++i) {
            const double even = places.size() == 1 ? 0.5 : static_cast<double>(i) / static_cast<double>(places.size() - 1);
            *places[i].second = PlaceAt(line, line.isEven ? even : places[i].first);
        }
    }
}

} // namespace spark3d::drawing
