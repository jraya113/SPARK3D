#pragma once

#include "spark3d/assembly/constraint_types.hpp"
#include "spark3d/document/command_session.hpp"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace spark3d::document {

/// The parts of an assembly and what holds them, for programs that work out how they move.
struct Mechanism {
    struct Part {
        std::string featureId; // Empty for what was modeled in the assembly itself. That holds still
        std::string bodyId;
        std::string name;
        kernel::Plane3 place{};
        bool fixed = false;
        kernel::Shape shape{}; // In its own coordinates
        std::shared_ptr<const ComponentPart> source{};
    };
    struct Held {
        std::string featureId;
        std::string name;
        assembly::PartConstraint constraint{}; // Its numbers `a`, `b` and `c` count the parts
        assembly::JointPosition position{};    // Of a joint, now
        std::optional<assembly::Coupling> coupling{}; // Of a gear, a rack or a screw. It counts the entries of `held`
    };
    std::vector<Part> parts;
    std::vector<Held> held; // Without those that do not work
};

/// Copies in a pattern of parts are no parts of their own here.
[[nodiscard]] Mechanism MechanismOf(const ICommandSession& session);

} // namespace spark3d::document
