#include "spark3d/machining/job.hpp"

#include "program_text.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <set>

namespace spark3d::machining {

namespace {

/// A DXF of the oldest kind, which every program for cutting machines reads
class DxfText {
public:
    DxfText() { text_ = "0\nSECTION\n2\nENTITIES\n"; }

    void Add(const kernel::PathLoop& loop, const char* layer) {
        for (const auto& piece : loop) {
            const double radius = std::hypot(piece.from.u - piece.center.u, piece.from.v - piece.center.v);
            if (piece.turn == 0.0) {
                Start("LINE", layer);
                Point(10, piece.from);
                Point(11, piece.to);
            } else if (std::abs(piece.turn) > 2.0 * std::numbers::pi - 1.0e-6) {
                Start("CIRCLE", layer);
                Point(10, piece.center);
                Number(40, radius);
            } else {
                Start("ARC", layer);
                Point(10, piece.center);
                Number(40, radius);
                // Counter-clockwise from the first angle to the second one
                Number(50, Angle(piece.turn > 0.0 ? piece.from : piece.to, piece.center));
                Number(51, Angle(piece.turn > 0.0 ? piece.to : piece.from, piece.center));
            }
        }
    }
    [[nodiscard]] std::string Finish() { return text_ + "0\nENDSEC\n0\nEOF\n"; }

private:
    static double Angle(const kernel::Vec2& p, const kernel::Vec2& center) {
        const double degrees = std::atan2(p.v - center.v, p.u - center.u) * 180.0 / std::numbers::pi;
        return degrees < 0.0 ? degrees + 360.0 : degrees;
    }
    void Start(const char* kind, const char* layer) { text_ += std::string("0\n") + kind + "\n8\n" + layer + "\n"; }
    void Number(int code, double value) { text_ += std::to_string(code) + "\n" + NumberText(value, 6) + "\n"; }
    void Point(int code, const kernel::Vec2& p) {
        Number(code, p.u);
        Number(code + 10, p.v);
    }

    std::string text_;
};

FlatJob JobOf(const FlatSetup& setup, const std::vector<kernel::FlatOutline>& parts) {
    FlatJob job;
    job.sheet = setup.sheet;
    job.parts = parts;
    job.width = setup.process.Width(setup.machine.kind);
    if (setup.machine.kind == MachineKind::Mill) {
        job.tabHeight = setup.process.tabs > 0 ? setup.process.tabHeight : 0.0;
        job.below = setup.process.below;
        job.cutLength = setup.process.tool.cutLength;
    }
    return job;
}

void AddNotes(const std::vector<FlatPart>& parts, const FlatSetup& setup, const Nest& nest, std::vector<std::string>& notes) {
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const auto& part = parts[i];
        const auto& name = part.name;
        if (nest.missing[i] > 0) {
            notes.push_back(name + ": " + std::to_string(nest.missing[i]) + " of " + std::to_string(part.quantity) + " do not fit on the sheets.");
        }
        if (part.outline.thickness > 0.0 && std::abs(part.outline.thickness - setup.sheet.thickness) > 0.05) {
            notes.push_back(name + " is " + NumberText(part.outline.thickness, 2) + " mm thick, and the sheet " +
                            NumberText(setup.sheet.thickness, 2) + " mm.");
        }
        if (!part.outline.isExact) {
            notes.push_back(name + " has more than upright edges. Only its largest outline is cut.");
        }
    }
}

} // namespace

std::string SheetDxf(const std::vector<kernel::FlatOutline>& parts, const Sheet& sheet) {
    DxfText out;
    const std::vector<kernel::Vec2> corners{{0.0, 0.0}, {sheet.width, 0.0}, {sheet.width, sheet.depth}, {0.0, sheet.depth}};
    kernel::PathLoop border;
    for (std::size_t i = 0; i < corners.size(); ++i) {
        border.push_back({corners[i], corners[(i + 1) % corners.size()], {}, 0.0});
    }
    out.Add(border, "SHEET");
    for (const auto& part : parts) {
        out.Add(part.border, "OUTLINE");
        for (const auto& hole : part.holes) {
            out.Add(hole, "HOLES");
        }
    }
    return out.Finish();
}

bool FlatResult::IsBlocked() const noexcept {
    return !problem.empty() || std::any_of(sheets.begin(), sheets.end(), [](const SheetResult& sheet) { return sheet.review.IsBlocked(); });
}

FlatResult RunFlat(const FlatSetup& setup, const std::vector<FlatPart>& parts, const std::atomic<bool>* cancel) {
    FlatResult out;
    out.problem = ProblemOf(setup.process, setup.machine, setup.sheet);
    if (!out.problem.empty()) {
        return out;
    }
    out.nest = NestParts(parts, setup.sheet, cancel);
    out.problem = out.nest.problem;
    if (out.problem.empty() && out.nest.placements.empty()) {
        out.problem = "None of the parts fits on the sheet.";
    }
    if (!out.problem.empty() || (cancel != nullptr && *cancel)) {
        return out;
    }
    AddNotes(parts, setup, out.nest, out.notes);
    std::set<std::string> notes;
    for (int number = 0; number < out.nest.sheets && !(cancel != nullptr && *cancel); ++number) {
        auto& sheet = out.sheets.emplace_back();
        for (const auto& placement : out.nest.placements) {
            if (placement.sheet == number) {
                sheet.parts.push_back(Placed(parts[placement.part].outline, placement));
            }
        }
        const auto paths = MakeFlatPaths(sheet.parts, setup.process, setup.machine, setup.sheet);
        notes.insert(paths.notes.begin(), paths.notes.end());
        if (!paths.problem.empty()) {
            out.problem = paths.problem;
            return out;
        }
        const std::string name = (setup.name.empty() ? "Sheet" : setup.name) + " " + std::to_string(number + 1);
        sheet.file = WriteFlatProgram(paths.motions, setup.process, setup.machine, {name, setup.zeroPoint, 3.0});
        sheet.review = ReviewFlatProgram(sheet.file.text, setup.machine, JobOf(setup, sheet.parts));
        sheet.dxf = SheetDxf(sheet.parts, setup.sheet);
    }
    out.notes.insert(out.notes.end(), notes.begin(), notes.end());
    return out;
}

} // namespace spark3d::machining
