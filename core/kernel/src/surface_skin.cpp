#include "occt_helpers.hpp"
#include "surface_skin.hpp"

#include <BSplCLib.hxx>
#include <Geom_BSplineCurve.hxx>
#include <NCollection_Array1.hxx>
#include <NCollection_Array2.hxx>
#include <TopoDS.hxx>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

// Chains of edges, and the surface that is spread between two of them.
namespace spark3d::kernel::blending {

namespace {

constexpr int kSkinDegree = 5;
constexpr int kMostSpans = 512;

/// How far the two chains are from each other when they run side by side.
double Spread(const Chain& a, const Chain& b) {
    constexpr int kSteps = 24;
    double sum = 0.0;
    for (int i = 0; i <= kSteps; ++i) {
        const double at = static_cast<double>(i) / kSteps;
        sum += a.PointAt(at).SquareDistance(b.PointAt(at));
    }
    return sum;
}

} // namespace

occ::handle<Geom_BSplineSurface> Skin(const std::function<std::optional<Poles>(double)>& curve, bool closed, const AcrossKnots& across) {
    constexpr int kExtra = 8;
    for (int spans = 8; spans <= kMostSpans; spans *= 2) {
        const int extra = closed ? kExtra : 0;
        const int rows = spans + 1 + 2 * extra;
        std::vector<Poles> poles;
        std::vector<double> places;
        for (int i = -extra; i <= spans + extra; ++i) {
            places.push_back(static_cast<double>(i) / spans);
            auto row = curve(places.back());
            if (!row) {
                return {};
            }
            poles.push_back(std::move(*row));
        }
        const int width = static_cast<int>(poles.front().size());
        NCollection_Array1<double> flat(1, rows + kSkinDegree + 1);
        NCollection_Array1<double> at(1, rows);
        NCollection_Array1<int> orders(1, rows);
        orders.Init(0);
        NCollection_Array1<double> values(1, rows * width * 3);
        for (int i = 0; i < rows; ++i) {
            at(i + 1) = places[static_cast<std::size_t>(i)];
            for (int k = 0; k < width; ++k) {
                const gp_Pnt& p = poles[static_cast<std::size_t>(i)][static_cast<std::size_t>(k)];
                for (int axis = 0; axis < 3; ++axis) {
                    values(3 * (i * width + k) + axis + 1) = p.Coord(axis + 1);
                }
            }
        }
        for (int i = 1; i <= kSkinDegree + 1; ++i) {
            flat(i) = places.front();
            flat(rows + i) = places.back();
        }
        std::vector<double> inner;
        for (int i = 1; i < rows - kSkinDegree; ++i) {
            double sum = 0.0;
            for (int j = 0; j < kSkinDegree; ++j) {
                sum += places[static_cast<std::size_t>(i + j)];
            }
            flat(kSkinDegree + 1 + i) = sum / kSkinDegree;
            inner.push_back(sum / kSkinDegree);
        }
        int problem = 0;
        BSplCLib::Interpolate(kSkinDegree, flat, at, orders, width * 3, values(1), problem);
        if (problem != 0) {
            return {};
        }
        NCollection_Array2<gp_Pnt> grid(1, rows, 1, width);
        for (int i = 0; i < rows; ++i) {
            for (int k = 0; k < width; ++k) {
                const int start = 3 * (i * width + k);
                grid(i + 1, k + 1) = gp_Pnt(values(start + 1), values(start + 2), values(start + 3));
            }
        }
        NCollection_Array1<double> uKnots(1, static_cast<int>(inner.size()) + 2);
        NCollection_Array1<int> uCounts(1, uKnots.Length());
        uCounts.Init(1);
        uKnots(1) = places.front();
        uKnots(uKnots.Upper()) = places.back();
        uCounts(1) = uCounts(uCounts.Upper()) = kSkinDegree + 1;
        for (std::size_t i = 0; i < inner.size(); ++i) {
            uKnots(static_cast<int>(i) + 2) = inner[i];
        }
        NCollection_Array1<double> vKnots(1, static_cast<int>(across.values.size()));
        NCollection_Array1<int> vCounts(1, vKnots.Length());
        for (std::size_t i = 0; i < across.values.size(); ++i) {
            vKnots(static_cast<int>(i) + 1) = across.values[i];
            vCounts(static_cast<int>(i) + 1) = across.counts[i];
        }
        occ::handle<Geom_BSplineSurface> surface =
            new Geom_BSplineSurface(grid, uKnots, vKnots, uCounts, vCounts, kSkinDegree, across.degree);
        double worst = 0.0;
        for (int i = 0; i < spans && worst <= kExact; ++i) {
            const double middle = (i + 0.5) / spans;
            const auto wanted = curve(middle);
            if (!wanted) {
                return {};
            }
            const occ::handle<Geom_BSplineCurve> made = occ::down_cast<Geom_BSplineCurve>(surface->UIso(middle));
            for (int k = 0; k < width; ++k) {
                worst = std::max(worst, made->Pole(k + 1).Distance((*wanted)[static_cast<std::size_t>(k)]));
            }
        }
        if (worst <= kExact) {
            if (closed) {
                surface->Segment(0.0, 1.0, across.values.front(), across.values.back());
            }
            return surface;
        }
    }
    return {};
}

Poles FirstPoles(const gp_Pnt& start, const std::vector<gp_Vec>& derivatives, int degree, double span) {
    // The differences between the poles: the k-th is (d - k)! / d! times the k-th derivative.
    std::vector<gp_Vec> steps;
    double factor = 1.0;
    for (std::size_t k = 0; k < derivatives.size(); ++k) {
        factor *= span / (degree - static_cast<int>(k));
        steps.push_back(derivatives[k] * factor);
    }
    Poles poles{start};
    for (std::size_t i = 1; i <= derivatives.size(); ++i) {
        gp_Vec offset;
        double choose = 1.0;
        for (std::size_t k = 1; k <= i; ++k) {
            choose = choose * static_cast<double>(i - k + 1) / static_cast<double>(k);
            offset += steps[k - 1] * choose;
        }
        poles.push_back(start.Translated(offset));
    }
    return poles;
}

Result<Chain> ChainOf(const BlendRim& rim) {
    using Outcome = Result<Chain>;
    const TopoDS_Shape body = rim.body ? UnwrapShape(rim.body) : TopoDS_Shape();
    const ShapeMap all = SubShapes(body, TopAbs_EDGE);
    std::vector<Link> open;
    for (const int index : rim.edges) {
        if (index < 0 || index >= all.Extent()) {
            return Outcome::Failure("An edge is missing");
        }
        Link link;
        link.all = BordersOf(body, TopoDS::Edge(all(index + 1)));
        if (link.all.empty()) {
            return Outcome::Failure("Select edges of a face");
        }
        link.border = link.all.front();
        link.length = GCPnts_AbscissaPoint::Length(BRepAdaptor_Curve(link.border.edge));
        open.push_back(std::move(link));
    }
    if (open.empty()) {
        return Outcome::Failure("Select at least one edge on each side");
    }
    Chain chain;
    chain.links.push_back(open.front());
    open.erase(open.begin());
    const auto meets = [](const gp_Pnt& a, const gp_Pnt& b) { return a.Distance(b) < 10.0 * kSewing; };
    while (!open.empty()) {
        const gp_Pnt start = chain.links.front().PointAt(0.0);
        const gp_Pnt end = chain.links.back().PointAt(1.0);
        bool found = false;
        for (auto it = open.begin(); it != open.end() && !found; ++it) {
            for (const bool turned : {false, true}) {
                it->turned = turned;
                if (meets(it->PointAt(0.0), end)) {
                    chain.links.push_back(*it);
                    found = true;
                } else if (meets(it->PointAt(1.0), start)) {
                    chain.links.insert(chain.links.begin(), *it);
                    found = true;
                }
                if (found) {
                    break;
                }
            }
            if (found) {
                open.erase(it);
                break;
            }
        }
        if (!found) {
            return Outcome::Failure("The edges of one side must follow on each other");
        }
    }
    chain.closed = meets(chain.links.front().PointAt(0.0), chain.links.back().PointAt(1.0));
    // The faces of one side should follow on each other as well.
    for (std::size_t i = 0; i < chain.links.size(); ++i) {
        auto& link = chain.links[i];
        if (rim.otherFace && link.all.size() < 2) {
            return Outcome::Failure("There is no second face beside this edge");
        }
        std::size_t choice = rim.otherFace ? 1 : 0;
        if (i > 0 && link.all.size() > 1) {
            const auto before = chain.links[i - 1].border.At(chain.links[i - 1].ParameterAt(1.0));
            double best = std::numeric_limits<double>::max();
            for (std::size_t k = 0; k < link.all.size() && before; ++k) {
                const auto here = link.all[k].At(link.ParameterAt(0.0));
                const double angle = here ? here->ahead.Angle(before->ahead) : best;
                if (angle < best) {
                    best = angle;
                    choice = k;
                }
            }
        }
        link.border = link.all[choice];
    }
    chain.SpreadByLength();
    return Outcome::Success(std::move(chain));
}

bool HasCorner(const Chain& chain) {
    const std::size_t count = chain.links.size();
    for (std::size_t i = 0; i < count; ++i) {
        if (i + 1 == count && !chain.closed) {
            break;
        }
        const Link& one = chain.links[i];
        const Link& next = chain.links[(i + 1) % count];
        const auto a = one.border.At(one.ParameterAt(1.0));
        const auto b = next.border.At(next.ParameterAt(0.0));
        if (!a || !b || a->ahead.Angle(b->ahead) > 10.0 * kStraight || one.RunAt(1.0).Angle(next.RunAt(0.0)) > 10.0 * kStraight) {
            return true;
        }
    }
    return false;
}

void Align(Chain& a, Chain& b) {
    const bool inPairs = a.links.size() == b.links.size() && a.closed == b.closed;
    std::vector<Chain> tries;
    for (const bool turned : {false, true}) {
        Chain one = b;
        if (turned) {
            one.Turn();
        }
        if (one.IsRound()) {
            const gp_Pnt start = a.PointAt(0.0);
            double nearest = std::numeric_limits<double>::max();
            const auto look = [&](double from, double to) {
                constexpr int kSteps = 48;
                double best = one.shift;
                for (int i = 0; i <= kSteps; ++i) {
                    Chain moved = one;
                    moved.shift = from + (to - from) * i / kSteps;
                    const double distance = moved.PointAt(0.0).Distance(start);
                    if (distance < nearest - 1.0e-9) {
                        nearest = distance;
                        best = moved.shift;
                    }
                }
                one.shift = best;
            };
            look(0.0, 1.0);
            for (double width = 1.0 / 48.0; width > 1.0e-6; width /= 20.0) {
                look(one.shift - width, one.shift + width);
            }
            tries.push_back(one);
        } else if (one.closed && a.closed) {
            for (std::size_t i = 0; i < one.links.size(); ++i) {
                std::rotate(one.links.begin(), one.links.begin() + 1, one.links.end());
                one.SpreadByLength();
                if (inPairs) {
                    one.ends = a.ends;
                }
                tries.push_back(one);
            }
        } else {
            if (inPairs) {
                one.ends = a.ends;
            }
            tries.push_back(one);
        }
    }
    b = *std::min_element(tries.begin(), tries.end(), [&](const Chain& x, const Chain& y) { return Spread(a, x) < Spread(a, y); });
}

std::optional<Poles> EndPoles(const Chain::Place& place, const BlendRim& rim, int degree, double distance) {
    const auto point = place.link->border.At(place.link->ParameterAt(place.part));
    if (!point) {
        return std::nullopt;
    }
    std::vector<gp_Vec> derivatives;
    if (rim.smoothness != Smoothness::Touching) {
        const auto all = point->spot.Follow(gp_Vec(point->ahead) * (rim.tension * distance), {}, {});
        derivatives.assign(all.begin(), all.begin() + static_cast<int>(rim.smoothness));
    }
    return FirstPoles(point->spot.at, derivatives, degree, 1.0);
}

} // namespace spark3d::kernel::blending
