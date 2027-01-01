#pragma once

#include "constraint_terms.hpp"
#include "small_matrix.hpp"

#include <array>
#include <cstddef>
#include <vector>

namespace spark3d::assembly::solving {

/// The equations of some constraints for some parts. Six unknowns for each part: a move, divided by
/// the size, and a turn around the middle of the part.
class Equations {
public:
    Equations(std::vector<RigidPart>& parts, const std::vector<PartConstraint>& constraints,
              const std::vector<Link>& links, std::vector<int> moving, std::vector<std::size_t> used);

    [[nodiscard]] double Size() const { return size_; }
    [[nodiscard]] std::size_t Unknowns() const { return 6 * moving_.size(); }
    [[nodiscard]] double SenseOf(std::size_t i) const { return sense_[i]; }

    [[nodiscard]] std::vector<double> Residuals(bool withLimits = true) const;

    [[nodiscard]] Matrix Derivatives(bool withLimits = true);

    void Apply(const std::vector<double>& x);

    [[nodiscard]] std::vector<Plane3> Places() const;
    void SetPlaces(const std::vector<Plane3>& places);

    /// Levenberg and Marquardt's method. Its short steps keep the parts near where they were.
    [[nodiscard]] bool Settle(int iterations);

    /// Keeps the turns below `most` radians, where a step still goes the right way.
    static void Shorten(std::vector<double>& x, double most);

private:
    /// Axes or points that lie in one place and should have a distance show no way to go. This gives them one.
    void PartCoincident();
    [[nodiscard]] const Plane3& PlaceOf(int part) const { return parts_[static_cast<std::size_t>(part)].place; }
    void Add(std::size_t i, bool withLimits, std::vector<double>& out) const;
    [[nodiscard]] Plane3 Stepped(int part, const std::array<double, 6>& x) const;

    std::vector<RigidPart>& parts_;
    const std::vector<PartConstraint>& constraints_;
    const std::vector<Link>& links_;
    std::vector<int> moving_;
    std::vector<std::size_t> used_;
    std::vector<double> sense_;
    double size_ = 1.0;
};

} // namespace spark3d::assembly::solving
