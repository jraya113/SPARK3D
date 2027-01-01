// The strength of welds, from the forces that pass through them.
#include "weld_strength.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"
#include "vec.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <iterator>
#include <map>
#include <utility>

namespace spark3d::simulation {

using kernel::WeldSection;

namespace {

/// The shortest weld that carries a load in EN 1993-1-8, 4.5.1. The force is spread over as much.
double LeastLength(double throat) {
    return std::max(30.0, 6.0 * throat);
}

/// Up to this length, EN 1993-1-8 lets a weld give way where it carries most and pass the load on (4.11).
double SharingLength(double throat) {
    return std::max(LeastLength(throat), 150.0 * throat);
}

const WeldedJoint* WeldWith(const std::vector<WeldedJoint>& welds, const std::string& bodyId) {
    const auto found = std::ranges::find(welds, bodyId, &WeldedJoint::bodyId);
    return found == welds.end() ? nullptr : &*found;
}

std::size_t NearestSection(const std::vector<WeldSection>& sections, const Vec3& at) {
    std::size_t best = 0;
    double least = std::numeric_limits<double>::max();
    for (std::size_t i = 0; i < sections.size(); ++i) {
        const auto& s = sections[i];
        const double distance = Length(Minus(at, Plus(s.root, Times(s.throat, 0.5 * s.size))));
        if (distance < least) {
            least = distance;
            best = i;
        }
    }
    return best;
}

/// A piece of a weld with what one of the parts does to it.
struct Piece {
    const WeldSection* section = nullptr;
    Vec3 force; // N
    std::string bodyId; // Of the weld

    [[nodiscard]] double Area() const { return section->length * section->size; }
};

/// What the part `from` does to the weld, along it. The other side of the weld shows the same, so that both count.
std::vector<Piece> PiecesOf(const WeldedJoint& weld, const std::string& from, const StudyResult& result, const std::vector<GlueForce>& glue) {
    std::vector<Piece> out;
    for (const auto& section : weld.sections) {
        out.push_back({&section, {}, weld.bodyId});
    }
    for (const auto& g : glue) {
        const bool isOn = result.parts[g.on].bodyId == weld.bodyId;
        if (!isOn && result.parts[g.from].bodyId != weld.bodyId) {
            continue;
        }
        const auto& part = result.parts[isOn ? g.from : g.on].bodyId;
        auto& force = out[NearestSection(weld.sections, g.at)].force;
        force = Plus(force, Times(g.force, 0.5 * (isOn ? 1.0 : -1.0) * (part == from ? 1.0 : -1.0)));
    }
    return out;
}

/// The mean stress on the throats of the pieces.
Vec3 MeanStress(const std::vector<const Piece*>& pieces) {
    Vec3 force;
    double area = 0.0;
    for (const auto* piece : pieces) {
        force = Plus(force, piece->force);
        area += piece->Area();
    }
    return Times(force, 1.0 / area);
}

/// The stress at a place, when the pieces carry their force and their moment like a stiff group: evenly, and growing with
/// the distance from their middle. This is how a weld is checked by hand.
Vec3 GroupStress(const std::vector<const Piece*>& pieces, const Vec3& at) {
    double area = 0.0;
    Vec3 middle;
    for (const auto* piece : pieces) {
        area += piece->Area();
        middle = Plus(middle, Times(piece->section->root, piece->Area()));
    }
    middle = Times(middle, 1.0 / area);
    Vec3 moment;
    Matrix<3> inertia{};
    for (const auto* piece : pieces) {
        const Vec3 arm = Minus(piece->section->root, middle);
        moment = Plus(moment, Cross(arm, piece->force));
        const auto r = Values(arm);
        for (std::size_t i = 0; i < 3; ++i) {
            for (std::size_t j = 0; j < 3; ++j) {
                inertia[i][j] += piece->Area() * ((i == j ? Dot(arm, arm) : 0.0) - r[i] * r[j]);
            }
        }
    }
    const auto axes = EigenOf(inertia);
    Vec3 turn;
    for (std::size_t i = 0; i < 3; ++i) {
        if (axes.values[i] > 1.0e-3 * axes.values[2]) { // A straight weld carries no moment around itself.
            const Vec3 axis{axes.vectors[i][0], axes.vectors[i][1], axes.vectors[i][2]};
            turn = Plus(turn, Times(axis, Dot(axis, moment) / axes.values[i]));
        }
    }
    return Plus(MeanStress(pieces), Cross(turn, Minus(at, middle)));
}

/// The factor for the kind of steel in EN 1993-1-8, table 4.1, by its tensile strength.
double SteelFactor(double breakMPa) {
    return breakMPa <= 370.0 ? 0.8 : breakMPa <= 430.0 ? 0.85
                                 : breakMPa <= 510.0   ? 0.9
                                                       : 1.0;
}

struct Strengths {
    double breaks = 0.0; // Of the weaker part, MPa. 0 when unknown
    double yields = 0.0;
};

/// Fills in the stress that counts, what is allowed, and the share.
void Judge(const WeldCheck& check, const Strengths& parts, const Vec3& way, const Vec3& stress, WeldForce& weld) {
    const double shear = std::hypot(weld.upward, weld.along);
    const double together = std::sqrt(weld.across * weld.across + 3.0 * shear * shear);
    const auto use = [&weld](double counts, double allowed) {
        weld.stress = counts;
        weld.allowed = allowed;
        weld.use = allowed > 0.0 ? counts / allowed : 0.0;
    };
    if (weld.isWhole) {
        use(together, check.code == WeldCode::Aisc ? 0.9 * parts.yields : parts.yields);
        return;
    }
    if (check.code == WeldCode::Aisc) {
        const double total = std::hypot(weld.across, shear);
        const double cosine = Length(stress) > 0.0 ? std::min(1.0, std::abs(Dot(Unit(stress), way))) : 1.0;
        const double more = check.strongerAcross ? 1.0 + 0.5 * std::pow(std::sqrt(1.0 - cosine * cosine), 1.5) : 1.0;
        use(total, 0.75 * 0.6 * check.fillerMPa * more);
        return;
    }
    constexpr double kPartial = 1.25; // The usual value for welds
    use(together, parts.breaks / (SteelFactor(parts.breaks) * kPartial));
    if (const double pull = 0.9 * parts.breaks / kPartial; pull > 0.0 && std::abs(weld.across) / pull > weld.use) {
        use(std::abs(weld.across), pull);
    }
}

Strengths WeakestOf(const StudyResult& result, const WeldedJoint& weld) {
    Strengths out{std::numeric_limits<double>::max(), std::numeric_limits<double>::max()};
    for (std::size_t p = 0; p < result.parts.size(); ++p) {
        if (std::ranges::find(weld.joined, result.parts[p].bodyId) != weld.joined.end()) {
            const auto& material = MaterialOf(result.study, p);
            out.breaks = std::min(out.breaks, material.breakMPa);
            out.yields = std::min(out.yields, material.yieldMPa);
        }
    }
    return out.breaks == std::numeric_limits<double>::max() ? Strengths{} : out;
}

void AddNotes(const WeldCheck& check, bool isShort, WeldForce& out) {
    if (check.code == WeldCode::Eurocode && !out.isWhole) {
        if (out.throat < 3.0 - 1.0e-6) {
            out.notes.push_back("EN 1993-1-8 asks for a throat of at least 3 mm");
        }
        if (isShort) {
            out.notes.push_back("A piece is too short to count in EN 1993-1-8, which asks for 30 mm and six times the throat");
        }
    }
    if (out.use <= 1.0 && out.spotUse > std::max(1.0, 3.0 * out.use) && !out.isWhole) {
        out.notes.push_back("The load is uneven. One place carries more than its share until the steel gives way a little there. That counts when the load comes and goes");
    }
    if (out.allowed <= 0.0) {
        out.notes.push_back("The material has no strength to compare with");
    }
}

/// The stresses of the standard at one place.
WeldForce At(const WeldSection& section, const Vec3& stress, const WeldCheck& check, const Strengths& strengths) {
    const Vec3 way = Unit(section.along);
    WeldForce here;
    here.at = section.root;
    here.throat = section.size;
    here.isWhole = section.isWhole;
    here.across = Dot(stress, Cross(section.throat, way));
    here.upward = Dot(stress, section.throat);
    here.along = Dot(stress, way);
    Judge(check, strengths, way, stress, here);
    return here;
}

double RankOf(const WeldForce& weld) {
    return weld.allowed > 0.0 ? weld.use : weld.stress;
}

/// The highest use of a short piece, as if nothing gave way.
double SpotUse(const std::vector<Piece>& pieces, const std::string& weldId, const WeldCheck& check, const Strengths& strengths) {
    double most = 0.0;
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        const auto& section = *pieces[i].section;
        std::vector<const Piece*> near;
        double length = 0.0;
        for (std::size_t k = i; k < pieces.size() && length < LeastLength(section.size); ++k) {
            if (pieces[k].bodyId != weldId || pieces[k].section->run != section.run) {
                break;
            }
            near.push_back(&pieces[k]);
            length += pieces[k].section->length;
        }
        if (!near.empty() && (length >= LeastLength(section.size) || i == 0 || pieces[i - 1].section->run != section.run)) {
            most = std::max(most, At(section, MeanStress(near), check, strengths).use);
        }
    }
    return most;
}

/// The place where the weld is used most. `pieces` are those of all welds between the two parts.
void FindWorst(const std::vector<Piece>& pieces, const WeldCheck& check, const Strengths& strengths, WeldForce& out) {
    double most = -1.0;
    for (const auto& piece : pieces) {
        if (piece.bodyId != out.bodyId) {
            continue;
        }
        const auto& section = *piece.section;
        std::vector<const Piece*> group;
        for (const auto& other : pieces) {
            if (Length(Minus(other.section->root, section.root)) <= SharingLength(section.size)) {
                group.push_back(&other);
            }
        }
        auto here = At(section, GroupStress(group, section.root), check, strengths);
        if (RankOf(here) > most) {
            most = RankOf(here);
            here.bodyId = out.bodyId;
            here.force = out.force;
            here.length = out.length;
            out = std::move(here);
        }
    }
    out.spotUse = SpotUse(pieces, out.bodyId, check, strengths);
}

bool HasShortPiece(const WeldedJoint& weld) {
    std::map<int, double> lengths;
    for (const auto& section : weld.sections) {
        lengths[section.run] += section.length;
    }
    return std::ranges::any_of(weld.sections, [&](const WeldSection& s) { return lengths[s.run] < LeastLength(s.size) - 1.0e-3; });
}

bool JoinsTheSame(const WeldedJoint& a, const WeldedJoint& b) {
    return a.joined.size() == b.joined.size() && std::ranges::is_permutation(a.joined, b.joined);
}

} // namespace

void PartOnlyAtWelds(Study& study, const std::vector<WeldedJoint>& welds) {
    const auto bodies = BodiesOf(study);
    std::vector<Contact> added;
    const auto add = [&](const std::string& a, const std::string& b, ContactKind kind) {
        const auto isPair = [&](const Contact& c) { return (c.bodyIds[0] == a && c.bodyIds[1] == b) || (c.bodyIds[0] == b && c.bodyIds[1] == a); };
        if (std::ranges::none_of(study.contacts, isPair) && std::ranges::none_of(added, isPair)) {
            added.push_back({0, {}, kind, {a, b}, 0.0});
        }
    };
    const auto isIn = [&](const std::string& id) { return std::ranges::find(bodies, id) != bodies.end(); };
    for (const auto& weld : welds) {
        if (!isIn(weld.bodyId)) {
            continue;
        }
        for (const auto& body : bodies) {
            if (body == weld.bodyId) {
                continue;
            }
            const bool isJoined = std::ranges::find(weld.joined, body) != weld.joined.end();
            add(weld.bodyId, body, isJoined ? ContactKind::Glued : ContactKind::None);
        }
        for (std::size_t i = 0; i < weld.joined.size(); ++i) {
            for (std::size_t j = i + 1; j < weld.joined.size(); ++j) {
                if (isIn(weld.joined[i]) && isIn(weld.joined[j])) {
                    add(weld.joined[i], weld.joined[j], ContactKind::None);
                }
            }
        }
    }
    study.contacts.insert(study.contacts.end(), added.begin(), added.end());
}

double WeldElementSize(const kernel::Shape& shape, const std::string& bodyId, const std::vector<WeldedJoint>& welds) {
    const auto* weld = WeldWith(welds, bodyId);
    if (!weld) {
        return 0.0;
    }
    if (!weld->sections.empty()) {
        return 0.9 * std::ranges::min_element(weld->sections, {}, &WeldSection::size)->size;
    }
    const auto volume = kernel::KernelAdapter::ComputeVolume(shape);
    double area = 0.0;
    for (const auto& face : kernel::KernelAdapter::EnumerateFaces(shape)) {
        area += face.area;
    }
    return volume && area > 0.0 ? 2.4 * std::abs(volume.value) / area : 0.0; // Its thickness, about
}

std::vector<WeldForce> CheckWelds(const StudyResult& result, const std::vector<WeldedJoint>& welds, const std::vector<GlueForce>& glue) {
    std::vector<WeldForce> out;
    for (const auto& part : result.parts) {
        const auto* weld = WeldWith(welds, part.bodyId);
        if (!weld || weld->joined.empty()) {
            continue;
        }
        WeldForce found;
        found.bodyId = weld->bodyId;
        for (const auto& s : weld->sections) {
            found.length += s.length;
        }
        Vec3 own;
        for (const auto& g : glue) { // On the weld, from the first part
            const auto& on = result.parts[g.on].bodyId;
            const auto& from = result.parts[g.from].bodyId;
            if (on == weld->bodyId && from == weld->joined.front()) {
                own = Plus(own, g.force);
            } else if (from == weld->bodyId && on == weld->joined.front()) {
                own = Minus(own, g.force);
            }
        }
        found.force = own;
        if (weld->sections.empty()) {
            found.notes.push_back("Only the force is known for this kind of weld");
        } else if (weld->joined.size() < 2) {
            found.notes.push_back("The weld joins two places of one part, so only the stress in the picture shows what it carries");
        } else {
            std::vector<Piece> pieces;
            for (const auto& other : welds) {
                if (JoinsTheSame(*weld, other)) {
                    auto more = PiecesOf(other, weld->joined.front(), result, glue);
                    std::move(more.begin(), more.end(), std::back_inserter(pieces));
                }
            }
            FindWorst(pieces, result.study.welds, WeakestOf(result, *weld), found);
            AddNotes(result.study.welds, HasShortPiece(*weld), found);
        }
        out.push_back(std::move(found));
    }
    return out;
}

} // namespace spark3d::simulation
