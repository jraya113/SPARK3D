// How often the loads can come and go before a crack starts beside a weld or in it.
#include "weld_fatigue.hpp"

#include "spark3d/simulation/fatigue.hpp"
#include "vec.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <tuple>
#include <utility>

namespace spark3d::simulation {

namespace {

constexpr double kFirst = 0.4;     // Of the thickness, from the edge of the weld to the first place that counts
constexpr double kSecond = 1.0;    // And to the second one
constexpr double kElement = 0.33;  // The size of the elements there. They have a node in the middle of each edge
constexpr double kGrowth = 0.35;   // Of the size with the distance
constexpr double kThick = 25.0;    // mm. Thicker parts last less long
constexpr double kThickPower = 0.3;

double ElementAt(const CrackPlace& place) {
    return kElement * place.thickness;
}

/// Finds the places near a point without looking at all of them.
class PlaceGrid {
public:
    PlaceGrid(std::vector<CrackPlace> places, double usual) : places_(std::move(places)), usual_(usual) {
        for (const auto& place : places_) {
            cell_ = std::max(cell_, Reach(place));
        }
        for (std::size_t i = 0; i < places_.size(); ++i) {
            cells_[KeyOf(places_[i].at)].push_back(i);
        }
    }
    [[nodiscard]] double SizeAt(const Vec3& p) const {
        double size = usual_;
        const auto [x, y, z] = KeyOf(p);
        for (int dx = -1; dx <= 1; ++dx) {
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dz = -1; dz <= 1; ++dz) {
                    const auto cell = cells_.find({x + dx, y + dy, z + dz});
                    if (cell == cells_.end()) {
                        continue;
                    }
                    for (const auto i : cell->second) {
                        const auto& place = places_[i];
                        const double distance = Length(Minus(p, place.at));
                        size = std::min(size, ElementAt(place) + kGrowth * std::max(0.0, distance - kSecond * place.thickness));
                    }
                }
            }
        }
        return size;
    }

private:
    using Key = std::tuple<int, int, int>;
    /// Where the elements have their usual size again.
    [[nodiscard]] double Reach(const CrackPlace& place) const {
        return kSecond * place.thickness + std::max(0.0, usual_ - ElementAt(place)) / kGrowth;
    }
    [[nodiscard]] Key KeyOf(const Vec3& p) const {
        const auto at = [this](double v) { return static_cast<int>(std::floor(v / cell_)); };
        return {at(p.x), at(p.y), at(p.z)};
    }

    std::vector<CrackPlace> places_;
    double usual_;
    double cell_ = 1.0;
    std::map<Key, std::vector<std::size_t>> cells_;
};

/// The stress in the surface of the parts.
class SurfaceStress {
public:
    struct Found {
        Stress stress{};
        std::size_t part = 0;
    };

    SurfaceStress(const StudyResult& result, const std::vector<std::string>& bodies) : result_(result) {
        for (std::size_t p = 0; p < result.parts.size(); ++p) {
            if (std::ranges::find(bodies, result.parts[p].bodyId) == bodies.end()) {
                continue;
            }
            for (std::size_t f = result.parts[p].faces.begin; f < result.parts[p].faces.end; ++f) {
                for (const auto& t : result.mesh.faces[f].triangles) {
                    const auto corner = [&](std::size_t i) { return result.mesh.nodes[static_cast<std::size_t>(t[i])]; };
                    Piece piece{&t, p, corner(0), Minus(corner(1), corner(0)), Minus(corner(2), corner(0)), {}, {}, 0.0};
                    piece.middle = Plus(piece.origin, Times(Plus(piece.u, piece.v), 1.0 / 3.0));
                    piece.normal = Unit(Cross(piece.u, piece.v));
                    piece.reach = std::max({Length(Minus(piece.origin, piece.middle)), Length(Minus(corner(1), piece.middle)), Length(Minus(corner(2), piece.middle))});
                    pieces_.push_back(piece);
                }
            }
        }
    }

    /// Nothing when the surface that looks to `normal` does not reach there.
    [[nodiscard]] std::optional<Found> At(const Vec3& p, const Vec3& normal, double tolerance) const {
        const Piece* best = nullptr;
        double least = tolerance;
        std::array<double, 2> place{};
        for (const auto& piece : pieces_) {
            const Vec3 d = Minus(p, piece.middle);
            const double most = piece.reach + tolerance;
            if (Dot(d, d) > most * most || Dot(piece.normal, normal) < 0.7) {
                continue;
            }
            const double height = std::abs(Dot(d, piece.normal));
            const auto [a, b] = Place(piece, p);
            constexpr double kEdge = 1.0e-3;
            if (height < least && a >= -kEdge && b >= -kEdge && a + b <= 1.0 + kEdge) {
                least = height;
                best = &piece;
                place = {a, b};
            }
        }
        if (!best) {
            return std::nullopt;
        }
        return Found{Between(*best, place[0], place[1]), best->part};
    }

private:
    struct Piece {
        const meshing::VolumeMesh::Triangle* nodes = nullptr;
        std::size_t part = 0;
        Vec3 origin, u, v, middle, normal;
        double reach = 0.0;
    };

    static std::array<double, 2> Place(const Piece& t, const Vec3& p) {
        const Vec3 d = Minus(p, t.origin);
        const double uu = Dot(t.u, t.u);
        const double uv = Dot(t.u, t.v);
        const double vv = Dot(t.v, t.v);
        const double whole = uu * vv - uv * uv;
        if (!(whole > 0.0)) {
            return {-1.0, -1.0};
        }
        return {(vv * Dot(d, t.u) - uv * Dot(d, t.v)) / whole, (uu * Dot(d, t.v) - uv * Dot(d, t.u)) / whole};
    }

    [[nodiscard]] Stress Between(const Piece& t, double a, double b) const {
        const double c = 1.0 - a - b;
        const std::array<double, 6> shares{c * (2.0 * c - 1.0), a * (2.0 * a - 1.0), b * (2.0 * b - 1.0), 4.0 * c * a, 4.0 * a * b, 4.0 * b * c};
        const auto& stress = result_.steps.front().stress;
        Stress out{};
        for (std::size_t n = 0; n < shares.size(); ++n) {
            for (std::size_t k = 0; k < out.size(); ++k) {
                out[k] += shares[n] * stress[static_cast<std::size_t>((*t.nodes)[n])][k];
            }
        }
        return out;
    }

    const StudyResult& result_;
    std::vector<Piece> pieces_;
};

double Across(const Stress& s, const Vec3& way) {
    return s[0] * way.x * way.x + s[1] * way.y * way.y + s[2] * way.z * way.z +
           2.0 * (s[3] * way.x * way.y + s[4] * way.y * way.z + s[5] * way.z * way.x);
}

/// The stress across the edge of a weld without the peak that its sharp corner makes.
struct EdgeStress {
    CrackPlace place;
    double stress = 0.0; // MPa
    std::size_t part = 0;
};

std::optional<EdgeStress> HotSpot(const SurfaceStress& surface, const CrackPlace& place) {
    const auto at = [&](double share) { return surface.At(Plus(place.at, Times(place.away, share * place.thickness)), place.normal, 0.2 * place.thickness); };
    const auto first = at(kFirst);
    const auto second = at(kSecond);
    if (!first || !second) {
        return std::nullopt;
    }
    const double stress = 1.67 * Across(first->stress, place.away) - 0.67 * Across(second->stress, place.away);
    return EdgeStress{place, stress * std::pow(std::max(1.0, place.thickness / kThick), kThickPower), first->part};
}

/// Along all edges of the weld. The mean over one thickness along the edge takes out how it jumps between the elements.
std::vector<EdgeStress> HotSpotsOf(const WeldedJoint& weld, const SurfaceStress& surface) {
    std::vector<EdgeStress> found;
    for (const auto& place : CrackPlacesOf(weld)) {
        if (const auto spot = HotSpot(surface, place)) {
            found.push_back(*spot);
        }
    }
    std::vector<EdgeStress> out = found;
    for (auto& spot : out) {
        double sum = 0.0;
        int count = 0;
        for (const auto& other : found) {
            const bool isBeside = other.part == spot.part && Dot(other.place.away, spot.place.away) > 0.95;
            if (isBeside && Length(Minus(other.place.at, spot.place.at)) <= 0.5 * spot.place.thickness) {
                sum += other.stress;
                ++count;
            }
        }
        spot.stress = sum / count;
    }
    return out;
}

/// Turns stress into life for a weld on one material.
class WeldCurve {
public:
    WeldCurve(const Study& study, const Material& material) : material_(material), settings_(study.fatigue), swings_(SwingsOf(study.fatigue)) {
        settings_.finish = SurfaceFinish::Welded;
        curve_ = CurveOf(material_, settings_).value;
    }
    [[nodiscard]] double LifeAt(double stress) const { return simulation::LifeAt(stress, swings_, curve_, material_, settings_.mean); }
    /// By how much the stress can grow so that it still lasts.
    [[nodiscard]] double Reserve(double stress) const {
        if (LifeAt(kMaxSafety * stress) >= settings_.wantedCycles) {
            return kMaxSafety;
        }
        double low = 0.0;
        double high = kMaxSafety;
        for (int i = 0; i < 50; ++i) {
            const double middle = 0.5 * (low + high);
            (LifeAt(middle * stress) >= settings_.wantedCycles ? low : high) = middle;
        }
        return low;
    }
    /// How much weaker a crack from the root makes a weld than one beside it: classes 36 and 90 for steel, 12 and 36 for aluminum.
    [[nodiscard]] double RootFactor() const { return material_.youngMPa >= kIron ? 90.0 / 36.0 : 36.0 / 12.0; }

private:
    static constexpr double kIron = 100000.0; // MPa. The stiffness of steel and iron is above it
    Material material_;
    FatigueSettings settings_;
    std::vector<LoadSwing> swings_;
    EnduranceCurve curve_;
};

WeldLife LifeOf(const std::string& bodyId, const WeldCurve& curve, double stress, double factor, const Vec3& at) {
    WeldLife life;
    life.bodyId = bodyId;
    life.at = at;
    life.stress = stress;
    life.cycles = std::min(curve.LifeAt(factor * stress), kEndlessCycles);
    life.reserve = curve.Reserve(factor * stress);
    return life;
}

std::size_t PartOf(const StudyResult& result, const std::string& bodyId) {
    return static_cast<std::size_t>(std::ranges::find(result.parts, bodyId, &MeshPart::bodyId) - result.parts.begin());
}

/// The life of the parts near the edge of the weld, as the colors show it.
void ShowNear(StudyResult& result, const CrackPlace& place, const WeldLife& life, std::size_t part, std::vector<double>& nearest) {
    auto& fatigue = *result.fatigue;
    for (std::size_t n = result.parts[part].nodes.begin; n < result.parts[part].nodes.end; ++n) {
        const Vec3 d = Minus(result.mesh.nodes[n], place.at);
        const double distance = Length(d);
        if (distance < place.reach && distance < nearest[n]) {
            nearest[n] = distance;
            fatigue.cycles[n] = life.cycles;
            fatigue.reserve[n] = life.reserve;
        }
    }
}

/// The shortest life and where it is, after the welds are in.
void FindShortest(FatigueResult& fatigue, const StudyResult& result, const std::vector<double>& nearest) {
    fatigue.lowestReserve = std::numeric_limits<double>::infinity();
    fatigue.weld = -1;
    for (std::size_t p = 0; p < result.parts.size(); ++p) {
        for (std::size_t n = result.parts[p].nodes.begin; n < result.parts[p].nodes.end; ++n) {
            if (nearest[n] == std::numeric_limits<double>::max() && fatigue.reserve[n] < fatigue.lowestReserve) {
                fatigue.lowestReserve = fatigue.reserve[n];
                fatigue.shortest = fatigue.cycles[n];
                fatigue.node = static_cast<int>(n);
                fatigue.part = p;
                const auto& s = result.steps.front().stress[n];
                const auto principal = PrincipalStresses(s);
                fatigue.stress = std::abs(principal[2]) > std::abs(principal[0]) ? -VonMises(s) : VonMises(s);
            }
        }
    }
    for (std::size_t i = 0; i < fatigue.welds.size(); ++i) {
        const auto& life = fatigue.welds[i];
        if (life.isKnown && life.reserve <= fatigue.lowestReserve) {
            fatigue.lowestReserve = life.reserve;
            fatigue.shortest = life.cycles;
            fatigue.stress = life.stress;
            fatigue.weld = static_cast<int>(i);
            fatigue.part = life.isAtRoot ? PartOf(result, life.bodyId) : PartOf(result, life.partId);
            const auto nodes = result.parts[fatigue.part].nodes;
            double least = std::numeric_limits<double>::max();
            for (std::size_t n = nodes.begin; n < nodes.end; ++n) {
                if (const double d = Length(Minus(result.mesh.nodes[n], life.at)); d < least) {
                    least = d;
                    fatigue.node = static_cast<int>(n);
                }
            }
        }
    }
}

} // namespace

std::vector<CrackPlace> CrackPlacesOf(const WeldedJoint& weld) {
    std::vector<CrackPlace> out;
    const auto& sections = weld.sections;
    for (std::size_t i = 0; i < sections.size(); ++i) {
        const auto& s = sections[i];
        const bool starts = !s.isRing && (i == 0 || sections[i - 1].run != s.run);
        const bool ends = !s.isRing && (i + 1 == sections.size() || sections[i + 1].run != s.run);
        for (const auto& toe : s.toes) {
            if (!(toe.thickness > 0.0)) {
                continue;
            }
            const double reach = std::max(kSecond * toe.thickness, 1.2 * Length(Minus(toe.at, s.root)));
            out.push_back({toe.at, toe.away, toe.normal, toe.thickness, reach});
            const Vec3 middle = Times(Plus(s.root, toe.at), 0.5);
            const Vec3 way = Unit(s.along);
            if (starts) {
                out.push_back({Minus(middle, Times(way, 0.5 * s.length)), Times(way, -1.0), toe.normal, toe.thickness, reach});
            }
            if (ends) {
                out.push_back({Plus(middle, Times(way, 0.5 * s.length)), way, toe.normal, toe.thickness, reach});
            }
        }
    }
    return out;
}

std::function<double(const Vec3&)> SizeAtWelds(const std::vector<WeldedJoint>& welds, double usual) {
    std::vector<CrackPlace> places;
    for (const auto& weld : welds) {
        const auto more = CrackPlacesOf(weld);
        places.insert(places.end(), more.begin(), more.end());
    }
    if (places.empty()) {
        return {};
    }
    // Shared, because a std::function is copied.
    return [grid = std::make_shared<const PlaceGrid>(std::move(places), usual)](const Vec3& p) { return grid->SizeAt(p); };
}

void AddWeldLives(StudyResult& result, const std::vector<WeldedJoint>& welds) {
    if (!result.fatigue || result.welds.empty()) {
        return;
    }
    std::vector<double> nearest(result.mesh.nodes.size(), std::numeric_limits<double>::max());
    for (const auto& weld : welds) {
        const std::size_t own = PartOf(result, weld.bodyId);
        if (own == result.parts.size()) {
            continue;
        }
        WeldLife worst;
        worst.bodyId = weld.bodyId;
        const SurfaceStress surface(result, weld.joined);
        std::map<std::size_t, WeldCurve> curves;
        const auto curveOf = [&](std::size_t part) -> const WeldCurve& { return curves.try_emplace(part, result.study, MaterialOf(result.study, part)).first->second; };
        const auto keep = [&worst](const WeldLife& life) {
            if (!worst.isKnown || life.reserve < worst.reserve) {
                worst = life;
                worst.isKnown = true;
            }
        };
        for (const auto& spot : HotSpotsOf(weld, surface)) {
            auto life = LifeOf(weld.bodyId, curveOf(spot.part), spot.stress, 1.0, spot.place.at);
            life.partId = result.parts[spot.part].bodyId;
            ShowNear(result, spot.place, life, spot.part, nearest);
            keep(life);
        }
        const auto force = std::ranges::find(result.welds, weld.bodyId, &WeldForce::bodyId);
        if (force != result.welds.end() && force->throat > 0.0 && !force->isWhole) {
            const auto& curve = curveOf(own);
            auto life = LifeOf(weld.bodyId, curve, std::hypot(force->across, force->upward), curve.RootFactor(), force->at);
            life.isAtRoot = true;
            keep(life);
        }
        for (std::size_t n = result.parts[own].nodes.begin; n < result.parts[own].nodes.end; ++n) {
            nearest[n] = 0.0;
            result.fatigue->cycles[n] = worst.isKnown ? worst.cycles : kEndlessCycles;
            result.fatigue->reserve[n] = worst.isKnown ? worst.reserve : kMaxSafety;
        }
        result.fatigue->welds.push_back(std::move(worst));
    }
    FindShortest(*result.fatigue, result, nearest);
}

} // namespace spark3d::simulation
