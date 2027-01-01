#include "openrocket_weights.hpp"

#include <algorithm>
#include <cmath>
#include <optional>

namespace spark3d::document::openrocket {

double PartWeights::RingHole(const Node& ring) const {
    if (const auto given = ring.Number("innerradius")) {
        return *given;
    }
    double hole = 0.0;
    const auto look = [&](const auto& self, const Node& n) -> bool {
        const auto parts = PartsIn(n);
        const bool here = std::any_of(parts.begin(), parts.end(), [&](const auto* c) { return c == &ring; });
        for (const auto* c : parts) {
            if (here && Is(*c, "innertube") && TubesOf(*c) == 1) {
                hole = std::max(hole, c->Number("outerradius", 0.0));
            }
            if (!here && self(self, *c)) {
                return true;
            }
        }
        return here;
    };
    look(look, rocket_);
    return hole;
}

double PartWeights::OwnMass(const Node& n, double around) const {
    const auto measured = WeighsAll(n) ? std::nullopt : n.Number("overridemass");
    return std::max(0.0, measured.value_or(CalculatedMass(n, around)));
}

double PartWeights::CalculatedMass(const Node& n, double around) const {
    const double density = Density(n);
    if (IsBody(n)) {
        const Piece* p = PieceOf(n);
        return p ? density * (Volume(p->section) + p->front.Volume() + p->rear.Volume()) : 0.0;
    }
    if (IsFins(n)) {
        const auto fins = FinsOf(n);
        return fins.outline.size() < 3 ? 0.0 : density * Volume(fins) + ExtraFinMass(n, fins.count);
    }
    const double length = LengthOf(n);
    if (Is(n, "masscomponent")) {
        return n.Number("mass", 0.0);
    }
    if (Is(n, "parachute")) {
        const double d = n.Number("diameter", 0.0);
        return 0.25 * kPi * d * d * density +
               n.Number("linecount", 0.0) * n.Number("linelength", 0.0) * Density(n, "linematerial");
    }
    if (Is(n, "streamer")) {
        return n.Number("striplength", 0.0) * n.Number("stripwidth", 0.0) * density;
    }
    if (Is(n, "shockcord")) {
        return n.Number("cordlength", 0.0) * density;
    }
    if (Is(n, "launchlug") || Is(n, "tubefinset")) {
        const int count = Is(n, "launchlug") ? Instances(n) : static_cast<int>(n.Number("fincount", 0.0));
        double outer = n.Number("radius", 0.0);
        if (Is(n, "tubefinset") && outer <= 0.0 && count > 2) { // On "auto", the tubes touch each other.
            const double share = std::sin(kPi / count);
            outer = around * share / (1.0 - share);
        }
        return count * density * TubeVolume(length, outer, outer - n.Number("thickness", 0.0));
    }
    if (Is(n, "railbutton")) {
        const double outer = 0.5 * n.Number("outerdiameter", 0.0);
        const double inner = 0.5 * n.Number("innerdiameter", 0.0);
        const double wide = n.Number("baseheight", 0.0) + n.Number("flangeheight", 0.0);
        const double narrow = std::max(0.0, n.Number("height", 0.0) - wide);
        return Instances(n) * (density * (TubeVolume(wide, outer, 0.0) + TubeVolume(narrow, inner, 0.0)) +
                               n.Number("screwmass", 0.0) + n.Number("nutmass", 0.0));
    }
    const double outer = OuterRadius(n, around);
    if (Is(n, "centeringring") || Is(n, "bulkhead")) {
        return Instances(n) * density * TubeVolume(length, outer, Is(n, "bulkhead") ? 0.0 : RingHole(n));
    }
    if (Is(n, "innertube") || Is(n, "tubecoupler") || Is(n, "engineblock")) {
        return TubesOf(n) * density * TubeVolume(length, outer, InnerRadius(n, around));
    }
    return 0.0;
}

double PartWeights::MassWithParts(const Node& n, double around) const {
    return WeighsAll(n) ? n.Number("overridemass", 0.0) : Sum(n, around);
}

double PartWeights::Sum(const Node& n, double around) const {
    const Piece* piece = PieceOf(n);
    const double inner = piece ? piece->Inner() : InnerRadius(n, around);
    double sum = OwnMass(n, around);
    for (const auto* c : PartsIn(n)) {
        sum += IsBeside(*c) ? 0.0 : MassWithParts(*c, Around(*c, n, inner));
    }
    return sum;
}

const Piece* PartWeights::PieceOf(const Node& n) const {
    const auto it = std::find_if(pieces_.begin(), pieces_.end(), [&n](const auto& p) { return p.node == &n; });
    return it == pieces_.end() ? nullptr : &*it;
}

double PartWeights::Around(const Node& n, const Node& host, double inner) const {
    const Piece* piece = Is(n, "tubefinset") ? PieceOf(host) : nullptr;
    return piece ? piece->section.aftRadius : inner;
}

bool PartWeights::WeighsAll(const Node& n) {
    return n.Number("overridemass") && !PartsIn(n).empty() &&
           (n.Text("overridesubcomponentsmass") == "true" || n.Text("overridesubcomponents") == "true");
}

double PartWeights::FactorOf(const Node& n, double above, double around) const {
    if (!WeighsAll(n)) {
        return above;
    }
    const double sum = Sum(n, around);
    return sum > 0.0 ? above * n.Number("overridemass", 0.0) / sum : above;
}

} // namespace spark3d::document::openrocket
