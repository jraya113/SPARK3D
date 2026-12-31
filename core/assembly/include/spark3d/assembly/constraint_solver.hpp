#pragma once

#include "spark3d/assembly/constraint_types.hpp"

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::assembly {

struct Link;

/// Finds places for the parts of an assembly at which all constraints hold together. Parts move as
/// little as possible, and not at all when everything holds already.
class ConstraintSolver {
public:
    ConstraintSolver(std::vector<RigidPart> parts, std::vector<PartConstraint> constraints);

    /// Moves the parts. Constraints that do not fit to the ones before them are left out, and
    /// `ErrorOf` says why.
    /// Returns true when every constraint holds.
    bool Solve();

    [[nodiscard]] const std::vector<RigidPart>& Parts() const { return parts_; }
    [[nodiscard]] const std::vector<PartConstraint>& Constraints() const { return constraints_; }
    /// What a link does with its joints. Nothing for other constraints, and for a link that cannot be used.
    [[nodiscard]] std::optional<Coupling> CouplingOf(std::size_t link) const;
    /// Goes back to places that `Parts` gave before.
    void SetParts(std::vector<RigidPart> parts) { parts_ = std::move(parts); }
    /// Empty when the constraint holds after Solve.
    [[nodiscard]] const std::string& ErrorOf(std::size_t constraint) const { return errors_[constraint]; }
    /// Earlier constraints that this one does not fit to: without any one of them it would hold. At
    /// most three, and none when no single one is the reason.
    [[nodiscard]] const std::vector<std::size_t>& ConflictsOf(std::size_t constraint) const { return conflicts_[constraint]; }
    /// Where a joint is now.
    [[nodiscard]] JointPosition PositionOf(std::size_t constraint) const;

    /// The phase of a link. See PartConstraint::phaseDeg.
    [[nodiscard]] double PhaseOf(std::size_t link) const { return constraints_[link].phaseDeg.value_or(0.0); }

    /// In how many ways each part can still move, from 0 to 6, also together with others.
    [[nodiscard]] std::vector<int> Freedom() const;
    /// And what these ways are.
    [[nodiscard]] std::vector<FreeMotions> Motions() const;

    /// Pulls a point of a part, in the coordinates of that part, towards a place in the model as far
    /// as the constraints let it. Call it after Solve.
    void Drag(int part, const kernel::Vec3& pointOnPart, const kernel::Vec3& target);

    /// Brings a constraint or a joint to another value, from where the parts are now, and the parts with
    /// it. Take small steps, so that they do not change sides on the way. An angle goes on past 180 degrees.
    /// Returns false and moves nothing when the parts cannot go there. Call it after Solve.
    bool Drive(std::size_t constraint, DrivenValue what, double value);

    ConstraintSolver(const ConstraintSolver&) = delete;
    ConstraintSolver& operator=(const ConstraintSolver&) = delete;
    ~ConstraintSolver();

private:
    /// Parts that hang together, with the constraints between them.
    struct Group {
        std::vector<int> parts; // Only those that can move
        std::vector<std::size_t> constraints;
    };
    [[nodiscard]] std::vector<Group> Groups() const;
    [[nodiscard]] bool SolveGroup(const Group& group);
    /// Solves from the places that the parts have, and lets the first one stay where it is if nothing is grounded.
    [[nodiscard]] bool Approach(const Group& group);
    [[nodiscard]] bool TurnTo(const Group& group, std::size_t constraint, double angleDeg);
    [[nodiscard]] bool Settle(const Group& group, int iterations);
    void TurnOpposites(const Group& group);
    [[nodiscard]] std::vector<std::size_t> FindConflicts(const Group& fitting, std::size_t constraint);
    void PrepareLinks();

    std::vector<RigidPart> parts_;
    std::vector<PartConstraint> constraints_;
    std::vector<std::string> errors_;
    std::vector<std::vector<std::size_t>> conflicts_; // By the index of the constraint
    std::optional<double> drivenAngle_;       // Of the Angle that Drive has moved. Also beyond 180
    std::optional<kernel::Vec3> drivenAxis_; // It turns around this, in the coordinates of its first part
    std::vector<Link> links_; // By the index of the constraint. Unused for those that are no links
};

} // namespace spark3d::assembly
