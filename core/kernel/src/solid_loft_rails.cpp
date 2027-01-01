#include "solid_loft_parts.hpp"

#include <BRepExtrema_DistShapeShape.hxx>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <memory>
#include <numbers>
#include <string>
#include <vector>

// The guide lines of a loft, and its slope at both ends.
namespace spark3d::kernel::lofting {

namespace {

/// How strongly a rail at `distance` around the outline pulls, when the next one is `reach` away.
double Pull(double distance, double reach) {
    if (distance >= reach) {
        return 0.0;
    }
    const double c = std::cos(0.5 * std::numbers::pi * distance / reach);
    return c * c;
}

} // namespace

std::string Loft::FindRails() {
    for (const auto& given : spec_.rails) {
        const TopoDS_Wire wire = TopoDS::Wire(UnwrapShape(given));
        const auto curve = std::make_shared<BRepAdaptor_CompCurve>(wire);
        std::vector<double> parameters;
        std::vector<double> places(sections_.size(), -1.0);
        for (std::size_t s = 0; s < sections_.size(); ++s) {
            const BRepExtrema_DistShapeShape touch(sections_[s].shape, wire);
            // Hand-drawn rails end on the outline only roughly.
            if (!touch.IsDone() || touch.NbSolution() < 1 || touch.Value() > 0.01) {
                return "Every guide rail must touch the outline of every section";
            }
            const gp_Pnt at = touch.PointOnShape2(1);
            parameters.push_back(ParameterAt(*curve, at));
            if (!sections_[s].isPoint) {
                places[s] = PlaceOf(sections_[s], at);
            }
        }
        const bool forward = parameters.back() > parameters.front();
        for (std::size_t s = 1; s < parameters.size(); ++s) {
            if ((parameters[s] > parameters[s - 1]) != forward || std::abs(parameters[s] - parameters[s - 1]) < 1.0e-9) {
                return "A guide rail must pass the sections in their order";
            }
        }
        if (sections_.front().isPoint) {
            places.front() = places[1];
        }
        if (sections_.back().isPoint) {
            places.back() = places[places.size() - 2];
        }
        for (std::size_t s = 1; s < places.size(); ++s) { // The shorter way around the outline
            places[s] -= sides_ * std::round((places[s] - places[s - 1]) / sides_);
        }
        rails_.push_back({Smooth<double>(stations_, places), [this, curve, parameters](double t) {
                              return OnRail(*curve, parameters, t);
                          }});
    }
    for (std::size_t a = 0; a < rails_.size(); ++a) {
        for (std::size_t b = a + 1; b < rails_.size(); ++b) {
            for (std::size_t s = 0; s < sections_.size(); ++s) {
                if (!sections_[s].isPoint && Around(rails_[a].place.At(stations_[s]), rails_[b].place.At(stations_[s])) < 0.02) {
                    return "Two guide rails touch a section at the same place";
                }
            }
        }
    }
    return {};
}

double Loft::ParameterAt(const BRepAdaptor_CompCurve& curve, const gp_Pnt& at) {
    const double first = curve.FirstParameter();
    const double step = (curve.LastParameter() - first) / 2000.0;
    double best = first;
    double least = std::numeric_limits<double>::max();
    for (int i = 0; i <= 2000; ++i) {
        if (const double d = curve.Value(first + step * i).SquareDistance(at); d < least) {
            least = d;
            best = first + step * i;
        }
    }
    double low = std::max(first, best - step);
    double high = std::min(curve.LastParameter(), best + step);
    for (int i = 0; i < 60; ++i) {
        const double a = low + (high - low) / 3.0;
        const double b = high - (high - low) / 3.0;
        if (curve.Value(a).SquareDistance(at) < curve.Value(b).SquareDistance(at)) {
            high = b;
        } else {
            low = a;
        }
    }
    return 0.5 * (low + high);
}

gp_XYZ Loft::OnRail(const BRepAdaptor_CompCurve& curve, const std::vector<double>& parameters, double t) const {
    std::size_t s = 0;
    while (s + 2 < stations_.size() && t > stations_[s + 1]) {
        ++s;
    }
    const double part = (t - stations_[s]) / (stations_[s + 1] - stations_[s]);
    double low = parameters[s];
    double high = parameters[s + 1];
    if (part <= 0.0 || part >= 1.0) {
        return curve.Value(part <= 0.0 ? low : high).XYZ();
    }
    const double plain = low + (high - low) * part;
    const gp_XYZ middle = Middles().At(t);
    const gp_XYZ normal = Normals().At(t);
    const auto level = [&](double at) { return (curve.Value(at).XYZ() - middle).Dot(normal); };
    if (level(low) >= 0.0 || level(high) <= 0.0) {
        return curve.Value(plain).XYZ();
    }
    for (int i = 0; i < 60; ++i) {
        const double half = 0.5 * (low + high);
        (level(half) < 0.0 ? low : high) = half;
    }
    return curve.Value(0.5 * (low + high)).XYZ();
}

Smooth<gp_XYZ> Loft::Middles() const {
    std::vector<gp_XYZ> all;
    for (const auto& section : sections_) {
        all.push_back(section.middle);
    }
    return {stations_, all};
}

Smooth<gp_XYZ> Loft::Normals() const {
    std::vector<gp_XYZ> all;
    for (const auto& section : sections_) {
        all.push_back(section.normal.XYZ());
    }
    return {stations_, all};
}

Smooth<gp_XYZ> Loft::LineThrough(std::size_t column) const {
    std::vector<gp_XYZ> all;
    for (const auto& section : sections_) {
        all.push_back(section.points[column]);
    }
    return {stations_, all};
}

gp_XYZ Loft::WantedSlope(const Section& end, const gp_XYZ& slope, double weight, std::size_t column) {
    if (!end.leave.empty()) {
        return end.leave[column] * weight;
    }
    const gp_XYZ normal = end.normal.XYZ();
    return end.isPoint ? (slope - normal * slope.Dot(normal)) * weight : normal * weight;
}

gp_XYZ Loft::SlopeAtEnd(const Smooth<gp_XYZ>& line, std::size_t column, bool atStart) const {
    const gp_XYZ slope = line.Slope(atStart ? stations_.front() : stations_.back());
    const double weight = atStart ? spec_.startWeight : spec_.endWeight;
    return weight > 0.0 ? WantedSlope(atStart ? sections_.front() : sections_.back(), slope, weight, column) : slope;
}

gp_XYZ Loft::Bent(const Smooth<gp_XYZ>& line, std::size_t column, double t) const {
    gp_XYZ at = line.At(t);
    const std::size_t last = stations_.size() - 1;
    if (spec_.startWeight > 0.0 && t < stations_[1]) {
        const double size = stations_[1] - stations_[0];
        const double part = (t - stations_[0]) / size;
        const gp_XYZ slope = line.Slope(stations_[0]);
        at += (WantedSlope(sections_[0], slope, spec_.startWeight, column) - slope) * (size * part * (1.0 - part) * (1.0 - part));
    }
    if (spec_.endWeight > 0.0 && t > stations_[last - 1]) {
        const double size = stations_[last] - stations_[last - 1];
        const double part = (stations_[last] - t) / size;
        const gp_XYZ slope = line.Slope(stations_[last]);
        at -= (WantedSlope(sections_[last], slope, spec_.endWeight, column) - slope) * (size * part * (1.0 - part) * (1.0 - part));
    }
    return at;
}

void Loft::FollowRails(std::vector<gp_XYZ>& row, double t) const {
    if (rails_.empty()) {
        return;
    }
    const std::vector<gp_XYZ> before = row;
    const auto on = [&](double place) {
        const double wrapped = place - sides_ * std::floor(place / sides_);
        const auto side = std::min(static_cast<int>(wrapped), sides_ - 1);
        const double part = (wrapped - side) * kAcross;
        const int step = std::min(static_cast<int>(part), kAcross - 1);
        const auto c = static_cast<std::size_t>(side * (kAcross + 1) + step);
        return before[c] + (before[c + 1] - before[c]) * (part - step);
    };
    std::vector<double> places;
    std::vector<gp_XYZ> moves;
    for (const auto& rail : rails_) {
        places.push_back(rail.place.At(t));
        moves.push_back(rail.at(t) - on(places.back()));
    }
    for (std::size_t c = 0; c < row.size(); ++c) {
        const double place = static_cast<double>(c / (kAcross + 1)) + static_cast<double>(c % (kAcross + 1)) / kAcross;
        for (std::size_t r = 0; r < rails_.size(); ++r) {
            // From this rail to the next one on that side of it. Alone, it reaches half around.
            double reach = 0.5 * sides_;
            double distance = Around(place, places[r]);
            if (rails_.size() > 1) {
                double up = sides_;
                double down = sides_;
                for (std::size_t o = 0; o < rails_.size(); ++o) {
                    if (o != r) {
                        const double gap = places[o] - places[r];
                        const double wrapped = gap - sides_ * std::floor(gap / sides_);
                        up = std::min(up, wrapped);
                        down = std::min(down, sides_ - wrapped);
                    }
                }
                const double forward = place - places[r] - sides_ * std::floor((place - places[r]) / sides_);
                if (forward <= up) {
                    distance = forward;
                    reach = up;
                } else if (sides_ - forward <= down) {
                    distance = sides_ - forward;
                    reach = down;
                } else {
                    continue;
                }
            }
            row[c] += moves[r] * Pull(distance, reach);
        }
    }
}

} // namespace spark3d::kernel::lofting
