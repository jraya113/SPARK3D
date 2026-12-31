#include "special_shapes.hpp"

#include "spark3d/bim/steel_sections.hpp"

#include <cmath>
#include <numbers>

namespace spark3d::bim {

namespace {

std::string ProblemOfTurns(const PartForm& form) {
    for (std::size_t i = 0; i + 1 < form.line.size(); ++i) {
        const Vec3& a = form.line[i];
        const Vec3& b = form.line[i + 1];
        if (std::hypot(b.x - a.x, b.y - a.y) < 0.05) {
            return "Two corners of the line are at the same place.";
        }
        if (i == 0) {
            continue;
        }
        const Vec3& before = form.line[i - 1];
        const double cross = (a.x - before.x) * (b.y - a.y) - (a.y - before.y) * (b.x - a.x);
        const double along = (a.x - before.x) * (b.x - a.x) + (a.y - before.y) * (b.y - a.y);
        if (std::abs(std::atan2(cross, along)) > 135.5 * std::numbers::pi / 180.0) {
            return "The line turns back too sharply. Give it one more corner.";
        }
    }
    return {};
}

bool GoesAlongLine(IfcElementType type) {
    return type == IfcElementType::Stair || type == IfcElementType::Ramp || type == IfcElementType::Railing || type == IfcElementType::CurtainWall;
}

/// What can be seen from the values alone. No shape is made from a form with such a problem.
std::string ProblemOfValues(IfcElementType type, const PartForm& form) {
    if (form.line.size() < 2 || form.line.size() > 200 || form.height <= 0.0 || form.frame <= 0.0) {
        return "The part needs a line, a height and a thickness.";
    }
    if (const std::string problem = ProblemOfTurns(form); !problem.empty()) {
        return problem;
    }
    if (type == IfcElementType::CurtainWall && form.line.size() != 2) {
        return "A glass wall goes straight from one point to another.";
    }
    if (type == IfcElementType::Railing || type == IfcElementType::CurtainWall) {
        constexpr double kLeast = 0.02;
        if (form.across < kLeast || (form.up != 0.0 && form.up < kLeast) || form.frame > 1.0) {
            return "The distances between posts, bars and frames have to be more than 20 mm.";
        }
        constexpr double kMostPieces = 50'000.0;
        const double pieces = type == IfcElementType::Railing ? RailingPieces(form) : GlassWallPieces(form);
        return pieces <= kMostPieces ? std::string() : "The part would have too many posts, bars or panes. Make the distances between them larger.";
    }
    if (form.width < 0.1) {
        return "The stair or ramp has to be wider than 100 mm.";
    }
    if (type == IfcElementType::Stair && (form.steps < 2 || form.steps > 200)) {
        return "A stair needs 2 to 200 steps.";
    }
    return {};
}

} // namespace

std::string ProblemOfSpecial(IfcElementType type, const PartForm& form) {
    if (type == IfcElementType::Roof && !form.slopes.empty()) {
        return ProblemOfRoof(form);
    }
    if (type == IfcElementType::Rebar) {
        const bool isGood = form.width > 0.001 && form.width < 0.2 && !form.line.empty() && !RodShape(form.line, form.width * 0.5, 0.0, kBarSides).triangles.empty();
        return isGood ? std::string() : "A reinforcement bar needs a line and a diameter between 1 and 200 mm.";
    }
    if (!GoesAlongLine(type)) {
        return {};
    }
    if (std::string problem = ProblemOfValues(type, form); !problem.empty()) {
        return problem;
    }
    if (type == IfcElementType::Railing || type == IfcElementType::CurtainWall) {
        return {};
    }
    return (type == IfcElementType::Stair ? StairShape(form) : RampShape(form)).triangles.empty()
               ? "The line is too short for the width and the landings. Make it longer between its corners."
               : std::string();
}

std::optional<ElementMesh> SpecialShape(IfcElementType type, const PartForm& form) {
    if (GoesAlongLine(type) && !ProblemOfValues(type, form).empty()) {
        return ElementMesh{};
    }
    switch (type) {
    case IfcElementType::Beam:
        return form.section.IsEmpty() || form.line.size() != 2 ? std::nullopt : std::optional(SectionShape(form));
    case IfcElementType::Roof:
        return form.slopes.empty() ? std::nullopt : std::optional(RoofShape(form));
    case IfcElementType::Stair:
        return StairShape(form);
    case IfcElementType::Ramp:
        return RampShape(form);
    case IfcElementType::Railing:
        return RailingShape(form);
    case IfcElementType::CurtainWall:
        return CurtainWallShape(form);
    case IfcElementType::Rebar:
        return RodShape(form.line, form.width * 0.5, 0.0, kBarSides);
    default:
        return std::nullopt;
    }
}

} // namespace spark3d::bim
