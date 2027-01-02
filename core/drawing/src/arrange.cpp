#include "spark3d/drawing/arrange.hpp"

#include "spark3d/drawing/dimensions.hpp"
#include "painter.hpp"
#include "vec.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <optional>
#include <set>
#include <tuple>
#include <utility>

namespace spark3d::drawing {

using namespace detail;

void ArrangeDimensions(std::vector<Dimension>& dimensions, const View& view, const ViewGeometry& geometry, bool clear,
                       DimensionStandard standard, double unit, const Styles& styles) {
    struct Line {
        Dimension* dimension;
        double low;
        double high;
        Vec2 half{}; // Of its text
        double from = 0.0; // With arrows and a text that have no room between the ends
        double to = 0.0;
        double side = 0.0; // At which end such a text stands
    };
    constexpr double kArrow = 4.0; // With the line behind it
    for (const bool level : {true, false}) {
        const auto along = [level](const Vec2& p) { return level ? p.u : p.v; };
        const auto across = [level](const Vec2& p) { return level ? p.v : p.u; };
        for (const double side : {-1.0, 1.0}) {
            const double edge = across(side < 0.0 ? geometry.low : geometry.high);
            std::vector<Line> lines;
            std::vector<Dimension*> ordinates;
            for (auto& d : dimensions) {
                if (d.view != view.id || side * (across(d.textAt) - edge) <= 0.0) {
                    continue; // What the user put inside the part stays there.
                }
                if (d.kind == (level ? DimensionKind::OrdinateX : DimensionKind::OrdinateY)) {
                    ordinates.push_back(&d);
                } else if (d.kind == (level ? DimensionKind::Horizontal : DimensionKind::Vertical)) {
                    if (const auto places = PlacesOf(geometry, d)) {
                        const auto [low, high] = std::minmax({along((*places)[0].from), along((*places)[1].from)});
                        lines.push_back({&d, low, high});
                    }
                }
            }
            std::stable_sort(lines.begin(), lines.end(), [](const Line& a, const Line& b) { return a.high - a.low < b.high - b.low - 1.0e-6; });
            const double middle = along(geometry.Center());
            for (auto& line : lines) {
                line.from = line.low;
                line.to = line.high;
                if (standard != DimensionStandard::Asme) {
                    continue;
                }
                auto shown = *line.dimension;
                shown.standard = standard;
                shown.unit = unit;
                shown.look = DimensionStyleOf(styles, shown.style);
                line.half = HalfOfText(shown, line.high - line.low);
                const double length = (line.high - line.low) * view.scale;
                const double half = level ? line.half.u : line.half.v;
                const double beyond = (2.0 * half + kArrow + 2.0) / view.scale;
                if (length < 2.0 * (half + 1.0)) {
                    // The text goes past the end that is closer to the edge of the part.
                    line.side = 0.5 * (line.low + line.high) < middle - 1.0e-6 ? -1.0 : 1.0;
                    (line.side < 0.0 ? line.from : line.to) += line.side * beyond;
                } else if (length < 2.0 * (half + 1.0 + kArrow)) {
                    line.from -= 2.0 * kArrow / view.scale;
                    line.to += 2.0 * kArrow / view.scale;
                }
            }
            std::vector<int> rows(lines.size(), 0);
            int count = 0;
            for (std::size_t i = 0; i < lines.size(); ++i) {
                for (std::size_t k = 0; k < i; ++k) {
                    const double shared = std::min(lines[i].to, lines[k].to) - std::max(lines[i].from, lines[k].from);
                    if (shared > 1.0e-6) {
                        rows[i] = std::max(rows[i], rows[k] + 1);
                    }
                }
                count = std::max(count, rows[i] + 1);
            }
            // How far each row is from the part. Numbers stay clear of the part, of the next line and of each other.
            std::vector<double> levels{kDimensionStart};
            for (int row = 1; row <= count; ++row) {
                levels.push_back(levels.back() + kDimensionStep);
            }
            if (!level && standard == DimensionStandard::Asme) {
                constexpr double kClear = 1.5;
                for (std::size_t row = 0; row < levels.size(); ++row) {
                    double least = row == 0 ? kDimensionStart : levels[row - 1] + kDimensionStep;
                    for (std::size_t i = 0; i < lines.size(); ++i) {
                        if (static_cast<std::size_t>(rows[i]) == row && row == 0) {
                            least = std::max(least, lines[i].half.u + kClear);
                        }
                        for (std::size_t k = 0; row > 0 && k < lines.size(); ++k) {
                            if (static_cast<std::size_t>(rows[k]) + 1 != row || static_cast<std::size_t>(rows[i]) != row) {
                                continue;
                            }
                            const double apart = 0.5 * std::abs(lines[i].low + lines[i].high - lines[k].low - lines[k].high) * view.scale;
                            const bool beside = apart < lines[i].half.v + lines[k].half.v + 0.5;
                            least = std::max(least, levels[row - 1] + kClear + (beside ? lines[i].half.u + lines[k].half.u : std::max(lines[i].half.u, lines[k].half.u)));
                        }
                    }
                    levels[row] = least;
                }
            }
            const auto place = [&](double at, int row) {
                const double away = edge + side * levels[static_cast<std::size_t>(row)] / view.scale;
                return level ? Vec2{at, away} : Vec2{away, at};
            };
            for (std::size_t i = 0; i < lines.size(); ++i) {
                auto& d = *lines[i].dimension;
                // A hint for DrawSize, which then knows at which end a text goes that has no room between the arrows
                const double hint = 1.0e-3 * lines[i].side * (lines[i].high - lines[i].low);
                d.textAt = place(0.5 * (lines[i].low + lines[i].high) + hint, rows[i]);
                d.clear = clear;
            }
            for (auto* d : ordinates) {
                d->textAt = place(along(d->textAt), count);
            }
        }
    }
}

namespace {

/// What a level or upright dimension says about the model: the axis, and the two places on it.
struct Extent {
    Vec3 axis{};
    double low = 0.0;
    double high = 0.0;
};

std::optional<Extent> ExtentOf(const View& view, const ViewGeometry& geometry, const Dimension& d) {
    const bool level = d.kind == DimensionKind::Horizontal || d.kind == DimensionKind::OrdinateX;
    if (!level && d.kind != DimensionKind::Vertical && d.kind != DimensionKind::OrdinateY) {
        return std::nullopt;
    }
    const auto places = PlacesOf(geometry, d);
    if (!places) {
        return std::nullopt;
    }
    Vec3 axis = level ? view.frame.right : view.frame.up;
    double from = level ? (*places)[0].from.u : (*places)[0].from.v;
    double to = level ? (*places)[1].from.u : (*places)[1].from.v;
    // Views from opposite sides count the same axis in opposite directions.
    if (axis.x + 1.0e-3 * axis.y + 1.0e-6 * axis.z < 0.0) {
        axis = {-axis.x, -axis.y, -axis.z};
        from = -from;
        to = -to;
    }
    return Extent{axis, std::min(from, to), std::max(from, to)};
}

bool IsSame(const Extent& a, const Extent& b) {
    const auto close = [](double x, double y) { return std::abs(x - y) < 1.0e-4; };
    return close(a.axis.x, b.axis.x) && close(a.axis.y, b.axis.y) && close(a.axis.z, b.axis.z) && close(a.low, b.low) && close(a.high, b.high);
}

/// Whether one of the sizes begins or ends at this place along the axis of `of`.
bool Says(const std::vector<Extent>& known, const Extent& of, double place) {
    return std::any_of(known.begin(), known.end(), [&](const Extent& each) {
        return IsSame({of.axis, 0.0, 0.0}, {each.axis, 0.0, 0.0}) && (std::abs(each.low - place) < 1.0e-3 || std::abs(each.high - place) < 1.0e-3);
    });
}

} // namespace

int DimensionViews(Drawing& drawing, Sheet& sheet, const std::vector<int>& views, const Model& model, const AutoOptions& options) {
    // A flat pattern has lengths of its own, so only views of the folded model are compared.
    std::vector<Extent> known;
    const auto learn = [&](const View& view, const ViewGeometry& geometry, const Dimension& d) {
        if (const auto extent = view.flat.empty() ? ExtentOf(view, geometry, d) : std::nullopt) {
            known.push_back(*extent);
        }
    };
    for (const auto& d : sheet.dimensions) {
        if (const auto* view = FindView(std::as_const(sheet), d.view)) {
            learn(*view, *model.Geometry(sheet, *view), d);
        }
    }
    int added = 0;
    for (const int id : views) {
        const auto* view = FindView(std::as_const(sheet), id);
        if (!view || view->pictorial) {
            continue;
        }
        const auto geometry = model.Geometry(sheet, *view);
        std::vector<Dimension> here;
        std::copy_if(sheet.dimensions.begin(), sheet.dimensions.end(), std::back_inserter(here), [id](const Dimension& d) { return d.view == id; });
        const int before = added;
        for (auto& d : AutoDimensions(*view, *geometry, here, options)) {
            const auto extent = view->flat.empty() ? ExtentOf(*view, *geometry, d) : std::nullopt;
            if (extent && std::any_of(known.begin(), known.end(), [&](const Extent& other) { return IsSame(*extent, other); })) {
                continue;
            }
            if (options.onlyHidden && extent && Says(known, *extent, extent->low) && Says(known, *extent, extent->high)) {
                continue;
            }
            learn(*view, *geometry, d);
            AddDimension(drawing, sheet, std::move(d));
            ++added;
        }
        if (added > before) {
            ArrangeDimensions(sheet.dimensions, *view, *geometry, false, drawing.standard, options.unit, drawing.styles);
        }
    }
    return added;
}

// --- Balloons ---

namespace {

/// A place on a visible line of the body, as far to the outside as possible.
std::optional<Vec2> VisiblePlace(const ViewGeometry& geometry, const std::vector<std::string>& bodies) {
    std::optional<Vec2> best;
    double farthest = -1.0;
    const auto isDrawn = [&](const Vec2& at) {
        return std::any_of(geometry.curves.begin(), geometry.curves.end(), [&](const DrawnCurve& drawn) {
            if (drawn.line != LineClass::Visible) {
                return false;
            }
            const auto& points = drawn.curve.points;
            const double slack = 1.0e-3 + 2.0e-3 * drawn.curve.radius;
            for (std::size_t i = 0; i + 1 < points.size(); ++i) {
                if (Distance(at, Closest(at, points[i], points[i + 1])) < slack) {
                    return true;
                }
            }
            return false;
        });
    };
    const Vec2 center = geometry.Center();
    for (const auto& edge : geometry.edges) {
        if (!edge.visible || std::find(bodies.begin(), bodies.end(), edge.body) == bodies.end()) {
            continue;
        }
        for (std::size_t i = 0; i + 1 < edge.points.size(); ++i) {
            // Not a corner, which often belongs to a neighbor too.
            const Vec2 at = edge.points.size() <= 3 ? Middle(edge.points[i], edge.points[i + 1]) : edge.points[std::max<std::size_t>(i, 1)];
            const double distance = Distance(at, center);
            if (distance > farthest && isDrawn(at)) {
                farthest = distance;
                best = at;
            }
        }
    }
    return best;
}

std::vector<Symbol*> BalloonsOf(Sheet& sheet, const View& view) {
    std::vector<Symbol*> out;
    for (auto& symbol : sheet.symbols) {
        if (symbol.view == view.id && std::holds_alternative<Balloon>(symbol.sign)) {
            out.push_back(&symbol);
        }
    }
    return out;
}

} // namespace

int AddBalloons(Drawing& drawing, Sheet& sheet, const View& view, const ViewGeometry& geometry, const DocumentInfo& info) {
    std::set<std::string> numbered;
    for (const auto& symbol : sheet.symbols) {
        if (const auto* balloon = std::get_if<Balloon>(&symbol.sign)) {
            numbered.insert(balloon->body);
        }
    }
    int added = 0;
    const auto known = InfoOf(info, sheet, view);
    for (const auto& part : known.parts) {
        if (std::any_of(part.bodies.begin(), part.bodies.end(), [&](const std::string& body) { return numbered.contains(body); })) {
            continue;
        }
        const auto tip = part.bodies.empty() ? std::nullopt : VisiblePlace(geometry, part.bodies);
        if (!tip) {
            continue; // Another view may show it.
        }
        // The edge knows which of the equal bodies it is, but any of them gives the same number.
        const Vec2 way = Unit(Sub(*tip, geometry.Center()));
        AddSymbol(drawing, sheet, {0, view.id, *tip, Add(ToSheet(view, *tip), Mul(way, 15.0)), Balloon{part.bodies.front()}});
        ++added;
    }
    return added;
}

void AlignBalloons(Sheet& sheet, const View& view, const ViewGeometry& geometry, BalloonSide side) {
    constexpr double kAway = 16.0;
    constexpr double kApart = 13.0;
    const auto balloons = BalloonsOf(sheet, view);
    const Vec2 low = ToSheet(view, geometry.low);
    const Vec2 high = ToSheet(view, geometry.high);
    const Vec2 middle = drawing::detail::Middle(low, high);
    std::array<std::vector<Symbol*>, 4> sides; // Above, below, left and right
    for (auto* balloon : balloons) {
        if (side != BalloonSide::Around) {
            sides[static_cast<std::size_t>(side) - 1].push_back(balloon);
            continue;
        }
        // Around, each one goes to the side that its arrow is closest to.
        const Vec2 tip = ToSheet(view, balloon->tip);
        const std::array distances{high.v - tip.v, tip.v - low.v, tip.u - low.u, high.u - tip.u};
        sides[static_cast<std::size_t>(std::min_element(distances.begin(), distances.end()) - distances.begin())].push_back(balloon);
    }
    for (std::size_t i = 0; i < sides.size(); ++i) {
        auto& row = sides[i];
        const bool level = i < 2;
        const auto along = [level](const Vec2& p) { return level ? p.u : p.v; };
        std::sort(row.begin(), row.end(), [&](const Symbol* a, const Symbol* b) { return along(a->tip) < along(b->tip); });
        // As close to its arrow as the neighbors allow.
        std::vector<double> places;
        for (const auto* each : row) {
            places.push_back(along(ToSheet(view, each->tip)));
        }
        if (side != BalloonSide::Around) { // In one line, even distances look best.
            const double length = std::max(along(high) - along(low), kApart * static_cast<double>(row.size() - (row.empty() ? 0U : 1U)));
            for (std::size_t k = 0; k < places.size(); ++k) {
                places[k] = row.size() < 2 ? along(middle) : along(middle) + length * (static_cast<double>(k) / static_cast<double>(row.size() - 1) - 0.5);
            }
        }
        for (int round = 0; round < 200; ++round) {
            bool moved = false;
            for (std::size_t k = 0; k + 1 < places.size(); ++k) {
                if (const double missing = kApart - (places[k + 1] - places[k]); missing > 1.0e-6) {
                    places[k] -= 0.5 * missing;
                    places[k + 1] += 0.5 * missing;
                    moved = true;
                }
            }
            if (!moved) {
                break;
            }
        }
        const double line = i == 0 ? high.v + kAway : i == 1 ? low.v - kAway : i == 2 ? low.u - kAway : high.u + kAway;
        for (std::size_t k = 0; k < row.size(); ++k) {
            row[k]->at = level ? Vec2{places[k], line} : Vec2{line, places[k]};
        }
    }
}

void NumberByBalloons(Drawing& drawing, const Sheet& sheet, const View& view, const ViewGeometry& geometry, const DocumentInfo& info) {
    std::vector<std::tuple<int, double, std::string>> found; // Side, place along it, body
    for (const auto& symbol : sheet.symbols) {
        const auto* balloon = std::get_if<Balloon>(&symbol.sign);
        if (!balloon || symbol.view != view.id) {
            continue;
        }
        // Along the top to the right, down the right side, back along the bottom and up the left side
        const Vec2 at = FromSheet(view, symbol.at);
        const std::array past{at.v - geometry.high.v, at.u - geometry.high.u, geometry.low.v - at.v, geometry.low.u - at.u};
        const auto side = std::max_element(past.begin(), past.end()) - past.begin();
        const std::array along{at.u, -at.v, -at.u, at.v};
        found.emplace_back(static_cast<int>(side), along[static_cast<std::size_t>(side)], balloon->body);
    }
    std::sort(found.begin(), found.end());
    std::vector<std::string> order;
    std::set<std::size_t> done;
    const auto parts = InOrder(InfoOf(info, SourceOf(sheet, view)).parts, drawing.partOrder);
    for (const auto& [side, along, body] : found) {
        for (std::size_t i = 0; i < parts.size(); ++i) {
            const auto& bodies = parts[i].bodies;
            if (std::find(bodies.begin(), bodies.end(), body) != bodies.end() && done.insert(i).second) {
                order.push_back(bodies.front());
            }
        }
    }
    for (std::size_t i = 0; i < parts.size(); ++i) { // The others keep their order.
        if (!done.contains(i) && !parts[i].bodies.empty()) { // One without bodies is not loaded.
            order.push_back(parts[i].bodies.front());
        }
    }
    // The parts of the other files of the drawing keep their numbers.
    std::copy_if(drawing.partOrder.begin(), drawing.partOrder.end(), std::back_inserter(order), [&](const std::string& body) {
        return std::none_of(parts.begin(), parts.end(), [&](const Part& part) { return std::find(part.bodies.begin(), part.bodies.end(), body) != part.bodies.end(); });
    });
    drawing.partOrder = std::move(order);
}

std::vector<Part> InOrder(std::vector<Part> parts, const std::vector<std::string>& order) {
    const auto rank = [&](const Part& part) {
        auto first = order.size();
        for (const auto& body : part.bodies) {
            first = std::min(first, static_cast<std::size_t>(std::find(order.begin(), order.end(), body) - order.begin()));
        }
        return first;
    };
    std::stable_sort(parts.begin(), parts.end(), [&](const Part& a, const Part& b) { return rank(a) < rank(b); });
    if (!order.empty()) { // The drawing has its own numbers.
        for (auto& part : parts) {
            part.item.clear();
        }
    }
    return parts;
}

int QuantityOf(const Part& part) {
    return part.count > 0 ? part.count : static_cast<int>(part.bodies.size());
}

std::string ItemOf(const std::vector<Part>& parts, std::size_t index) {
    return parts[index].item.empty() ? std::to_string(index + 1) : parts[index].item;
}

std::vector<const ViewSize*> SizesToRetrieve(const Sheet& sheet, const View& view, const ViewGeometry& geometry) {
    std::set<std::string> have;
    for (const auto& dimension : sheet.dimensions) {
        const View* other = FindView(sheet, dimension.view);
        if (other && SourceOf(sheet, *other) == SourceOf(sheet, view)) {
            have.insert(ModelSizeOf(dimension));
        }
    }
    std::vector<const ViewSize*> out;
    for (const auto& size : geometry.sizes) {
        if (!have.contains(size.id)) {
            out.push_back(&size);
        }
    }
    return out;
}

int RetrieveSizes(Drawing& drawing, Sheet& sheet, const std::vector<int>& views, const Model& model, const std::set<std::string>& wanted, double unit) {
    int added = 0;
    for (const int id : views) {
        const View* view = FindView(std::as_const(sheet), id);
        if (!view || view->pictorial) {
            continue;
        }
        const auto geometry = model.Geometry(sheet, *view);
        int here = 0;
        for (const auto* size : SizesToRetrieve(sheet, *view, *geometry)) {
            if (!wanted.empty() && !wanted.contains(size->id)) {
                continue;
            }
            auto dimension = DimensionFor(*view, *size);
            // Beside the view, on the side that is closest.
            constexpr double kBeside = 12.0; // mm on the sheet
            const double away = kBeside / view->scale;
            if (dimension.kind == DimensionKind::Horizontal) {
                dimension.textAt.v = 2.0 * size->middle.v > geometry->low.v + geometry->high.v + 1.0e-6 ? geometry->high.v + away : geometry->low.v - away;
            } else if (dimension.kind == DimensionKind::Vertical) {
                dimension.textAt.u = 2.0 * size->middle.u > geometry->low.u + geometry->high.u + 1.0e-6 ? geometry->high.u + away : geometry->low.u - away;
            }
            dimension.id = drawing.nextId++;
            dimension.unit = 1.0; // The document and the drawing give this and the standard again.
            dimension.standard = DimensionStandard::Asme;
            if (dimension.kind != DimensionKind::Angle) {
                const int digits = drawing.styles.dimensions.front().decimals;
                dimension.decimals = digits == DimensionStyle{}.decimals && unit > 1.0 ? 3 : digits;
            }
            sheet.dimensions.push_back(std::move(dimension));
            ++here;
        }
        if (here > 0) {
            ArrangeDimensions(sheet.dimensions, *view, *geometry, false, drawing.standard, unit, drawing.styles);
        }
        added += here;
    }
    return added;
}

} // namespace spark3d::drawing
