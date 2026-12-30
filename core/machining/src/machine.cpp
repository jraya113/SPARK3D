#include "spark3d/machining/machine.hpp"

#include <algorithm>
#include <cmath>

namespace spark3d::machining {

double Tool::CornerRadius() const noexcept {
    switch (shape) {
    case ToolShape::Flat:
        return 0.0;
    case ToolShape::Ball:
        return Radius();
    case ToolShape::Bull:
        return std::clamp(corner, 0.0, Radius());
    }
    return 0.0;
}

double Tool::Lift(double fromAxis) const noexcept {
    const double round = CornerRadius();
    const double out = std::clamp(fromAxis - (Radius() - round), 0.0, round);
    return round - std::sqrt(std::max(round * round - out * out, 0.0));
}

std::string ProblemOf(const Tool& tool) {
    const auto good = [](double value) { return std::isfinite(value) && value > 0.0 && value < 1.0e4; };
    if (tool.number < 1 || tool.number > 999) {
        return "The number of a tool must be between 1 and 999.";
    }
    if (!good(tool.diameter)) {
        return "The tool needs a diameter.";
    }
    if (tool.shape == ToolShape::Bull && !(tool.corner > 0.0 && tool.corner <= tool.Radius())) {
        return "The corner radius must be more than 0 and at most half of the diameter.";
    }
    if (!good(tool.cutLength) || !good(tool.reach)) {
        return "The tool needs the length of its cutting edges, and how far it sticks out of the holder.";
    }
    if (tool.cutLength > tool.reach) {
        return "The cutting edges cannot be longer than the part of the tool that sticks out of the holder.";
    }
    if (!std::isfinite(tool.holder) || tool.holder < tool.diameter) {
        return "The holder cannot be thinner than the tool.";
    }
    return {};
}

Machine UsualMachine(MachineKind kind, Controller controller) {
    Machine out;
    out.kind = kind;
    out.controller = controller;
    out.changesTools = kind == MachineKind::Mill && (controller == Controller::LinuxCnc || controller == Controller::Mach3);
    return out;
}

} // namespace spark3d::machining
