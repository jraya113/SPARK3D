#pragma once

#include "openrocket_parts.hpp"

#include <vector>

namespace spark3d::document::openrocket {

/// What the parts of a design weigh, as OpenRocket calculates it or as it was measured. In kilograms.
class PartWeights {
public:
    /// Both have to stay. `pieces` may get more of them.
    PartWeights(const Node& rocket, const std::vector<Piece>& pieces)
        : rocket_(rocket),
          pieces_(pieces) {}

    /// The hole of a centering ring on "auto" is as wide as the tubes that go through it.
    [[nodiscard]] double RingHole(const Node& ring) const;
    /// The weight of a part alone, in kilograms, as OpenRocket calculates it or as it was measured.
    [[nodiscard]] double OwnMass(const Node& n, double around) const;
    /// What a part sits on or in. Tubes as fins need the outer radius of their host.
    [[nodiscard]] double Around(const Node& n, const Node& host, double inner) const;
    /// What to multiply the weights of a part and its parts with, so that they add up to a weight
    /// that was measured for all of them together.
    [[nodiscard]] double FactorOf(const Node& n, double above, double around) const;

private:
    [[nodiscard]] double CalculatedMass(const Node& n, double around) const;
    [[nodiscard]] double MassWithParts(const Node& n, double around) const;
    [[nodiscard]] double Sum(const Node& n, double around) const;
    static bool WeighsAll(const Node& n);
    /// The piece that a nose, a tube or a transition has become.
    [[nodiscard]] const Piece* PieceOf(const Node& n) const;

    const Node& rocket_;
    const std::vector<Piece>& pieces_;
};

} // namespace spark3d::document::openrocket
