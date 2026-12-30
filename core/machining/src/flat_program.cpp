#include "spark3d/machining/flat_cut.hpp"

#include "program_text.hpp"

namespace spark3d::machining {

namespace {

void WriteRouter(const std::vector<Motion>& motions, const FlatProcess& process, const Machine& machine, const WriterOptions& options,
                 ProgramText& text) {
    const auto number = std::to_string(process.tool.number);
    text.Remark("Tool " + number + ", " + NumberText(process.tool.diameter, 3) + " mm");
    if (machine.changesTools) {
        text.Line("T" + number + " M6");
        text.Line("G43 H" + number);
    }
    text.Line("S" + NumberText(process.spindle, 0) + " M3");
    text.Pause(options.spinUp);
    text.FastHeight(motions.front().from.z);
    text.Fast(motions.front().from.x, motions.front().from.y);
    for (const auto& motion : motions) {
        text.Go(motion);
    }
    text.Line("M5");
}

void WriteBeam(const std::vector<Motion>& motions, const FlatProcess& process, const Machine& machine, ProgramText& text) {
    const bool isLaser = machine.kind == MachineKind::Laser;
    const bool isEven = isLaser && process.evenPower && machine.controller == Controller::Grbl;
    const std::string start = std::string(isEven ? "M4" : "M3") + (isLaser ? " S" + NumberText(process.power, 0) : "");
    if (isLaser) {
        text.LeaveOutHeights();
    } else {
        text.FastHeight(motions.front().from.z);
    }
    text.Fast(motions.front().from.x, motions.front().from.y);
    bool isOn = false;
    for (const auto& motion : motions) {
        if (motion.on != isOn) {
            text.Line(motion.on ? start : "M5");
            isOn = motion.on;
            if (isOn) {
                text.Pause(process.pierceTime);
            }
        }
        text.Go(motion);
    }
    if (isOn) {
        text.Line("M5");
    }
}

} // namespace

ProgramFile WriteFlatProgram(const std::vector<Motion>& motions, const FlatProcess& process, const Machine& machine,
                             const WriterOptions& options) {
    ProgramFile out;
    out.name = PlainText(options.name.empty() ? "Sheet" : options.name);
    if (motions.empty()) {
        return out;
    }
    ProgramText text(machine);
    text.Start(options.name, options.zeroPoint);
    if (machine.kind == MachineKind::Mill) {
        out.tools = {process.tool.number};
        WriteRouter(motions, process, machine, options, text);
    } else {
        WriteBeam(motions, process, machine, text);
    }
    text.Line("M30");
    out.text = text.Text();
    return out;
}

} // namespace spark3d::machining
