#include "spark3d/machining/flat_cut.hpp"

#include "cut_track.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <optional>

// Shares nothing with what plans the ways: it only looks at the program, and at the outlines as points.
namespace spark3d::machining {

std::int64_t PointField::Tile(double value) const {
    return static_cast<std::int64_t>(std::floor(std::clamp(value, -1.0e6, 1.0e6) / tile_));
}

namespace {

using kernel::FlatOutline;
using kernel::PathLoop;
using kernel::Vec2;

constexpr int kNever = std::numeric_limits<int>::max();
constexpr std::size_t kMostIssues = 100;

/// A place on an outline
struct Mark {
    Vec2 at{};
    bool isInner = false; // In a corner or a rounding that the cut is too wide for
};

/// Points on the closed line, not more than `step` apart. The part is on its left.
std::vector<Mark> MarksOn(const PathLoop& loop, double step, double width) {
    std::vector<Mark> out;
    const auto direction = [](const kernel::PathPiece& piece, double part) {
        const Vec2 a = piece.At(std::max(part - 0.001, 0.0));
        const Vec2 b = piece.At(std::min(part + 0.001, 1.0));
        return std::atan2(b.v - a.v, b.u - a.u);
    };
    for (std::size_t i = 0; i < loop.size(); ++i) {
        const auto& piece = loop[i];
        const auto& before = loop[(i + loop.size() - 1) % loop.size()];
        const double corner = std::remainder(direction(piece, 0.0) - direction(before, 1.0), 2.0 * std::numbers::pi);
        const double radius = std::hypot(piece.from.u - piece.center.u, piece.from.v - piece.center.v);
        const bool isTight = piece.turn < 0.0 && radius < width / 2.0 + 0.05;
        const int count = std::max(static_cast<int>(std::ceil(piece.Length() / step)), 1);
        for (int j = 0; j < count; ++j) {
            // Turning right goes around something that is not part of the body, from its outside
            out.push_back({piece.At(static_cast<double>(j) / count), isTight || (j == 0 && corner < -0.05)});
        }
    }
    return out;
}

/// When the last place of a line was cut
struct LoopReport {
    int freeAt = -1; // The number of the move. kNever when something is left
    bool isUntouched = true;
    Vec2 gap{};
};

class FlatChecker {
public:
    FlatChecker(const Program& program, const Machine& machine, const FlatJob& job)
        : program_(program), kind_(machine.kind), job_(job), half_(job.width / 2.0), step_(std::clamp(job.width / 4.0, 0.03, 0.5)),
          outlines_(half_ + step_), cuts_(half_ + job.tolerance + step_) {}

    void Run(FlatReview& review);

private:
    void ReadOutlines();
    void FollowProgram();
    void Follow(const Motion& motion, int number, bool isStart);
    void CheckHeights(const Motion& motion);
    [[nodiscard]] bool IsCutting(const Motion& motion) const;
    [[nodiscard]] bool IsInMaterial(const Vec2& p) const;
    void CheckParts();
    [[nodiscard]] LoopReport Look(const std::vector<Mark>& marks, bool isHole) const;
    void Tell(IssueKind kind, int line, const char* message, const Vec2& at, bool blocks = true);

    struct PartMarks {
        std::vector<std::vector<Mark>> loops; // The border first
        Extent extent;
    };

    const Program& program_;
    MachineKind kind_;
    const FlatJob& job_;
    double half_;
    double step_;
    PointField outlines_;
    PointField cuts_;
    std::vector<PartMarks> parts_;
    std::vector<Issue> issues_;
    double length_ = 0.0;
};

void FlatChecker::Tell(IssueKind kind, int line, const char* message, const Vec2& at, bool blocks) {
    const bool isKnown = std::any_of(issues_.rbegin(), issues_.rend(), [&](const Issue& issue) {
        return line != 0 && issue.kind == kind && issue.line == line;
    });
    if (isKnown || issues_.size() >= kMostIssues) {
        return;
    }
    Issue issue;
    issue.kind = kind;
    issue.line = line;
    issue.message = message;
    issue.blocks = blocks;
    issue.at = {at.u, at.v, 0.0};
    issue.hasPlace = true;
    issues_.push_back(std::move(issue));
}

void FlatChecker::ReadOutlines() {
    for (const auto& part : job_.parts) {
        PartMarks marks;
        marks.extent = ExtentOf(part.border);
        marks.loops.push_back(MarksOn(part.border, step_, job_.width));
        for (const auto& hole : part.holes) {
            marks.loops.push_back(MarksOn(hole, step_, job_.width));
        }
        for (const auto& loop : marks.loops) {
            for (const auto& mark : loop) {
                outlines_.Add({mark.at, 0.0, 0});
            }
        }
        parts_.push_back(std::move(marks));
    }
}

bool FlatChecker::IsInMaterial(const Vec2& p) const {
    for (const auto& part : parts_) {
        if (p.u < part.extent.min.u || p.v < part.extent.min.v || p.u > part.extent.max.u || p.v > part.extent.max.v) {
            continue;
        }
        bool isIn = false;
        for (const auto& loop : part.loops) {
            for (std::size_t i = 0; i < loop.size(); ++i) {
                const Vec2& a = loop[i].at;
                const Vec2& b = loop[(i + 1) % loop.size()].at;
                if ((a.v <= p.v) != (b.v <= p.v) && p.u < a.u + (b.u - a.u) * (p.v - a.v) / (b.v - a.v)) {
                    isIn = !isIn;
                }
            }
        }
        if (isIn) {
            return true;
        }
    }
    return false;
}

bool FlatChecker::IsCutting(const Motion& motion) const {
    return kind_ == MachineKind::Mill ? std::min(motion.from.z, motion.to.z) < -0.001 : motion.on;
}

void FlatChecker::CheckHeights(const Motion& motion) {
    const Vec2 at{motion.to.x, motion.to.y};
    const bool isUpwards = std::hypot(motion.to.x - motion.from.x, motion.to.y - motion.from.y) < 1.0e-6 && motion.to.z > motion.from.z;
    if (motion.rapid && !(kind_ == MachineKind::Mill && isUpwards)) {
        Tell(IssueKind::FastThroughMaterial, motion.line,
             kind_ == MachineKind::Mill ? "The tool goes through material at full speed." : "The machine cuts while it moves at full speed.", at);
    }
    if (kind_ != MachineKind::Mill) {
        return;
    }
    const double lowest = std::min(motion.from.z, motion.to.z);
    if (!motion.on) {
        Tell(IssueKind::SpindleOff, motion.line, "The tool goes into material while the spindle stands still.", at);
    }
    if (lowest < -job_.sheet.thickness - job_.below - 0.002) {
        Tell(IssueKind::CutsTable, motion.line, "The tool goes too deep below the sheet and can cut into the table.", at);
    }
    if (job_.cutLength > 0.0 && -lowest > job_.cutLength + 0.001) {
        Tell(IssueKind::ShankTouches, motion.line, "The cut is deeper than the edges of the tool are long.", at);
    }
}

void FlatChecker::Follow(const Motion& motion, int number, bool isStart) {
    CheckHeights(motion);
    const double length = motion.Length();
    length_ += length;
    const int count = std::max(static_cast<int>(std::ceil(length / step_)), 1);
    if (isStart && IsInMaterial({motion.from.x, motion.from.y})) {
        Tell(IssueKind::CutsPart, motion.line, "The cut begins inside a finished part.", {motion.from.x, motion.from.y});
    }
    const double allowed = half_ - job_.tolerance;
    for (int i = 0; i <= count; ++i) {
        const auto p = motion.At(static_cast<double>(i) / count);
        const Vec2 at{p.x, p.y};
        if (kind_ == MachineKind::Mill && p.z >= 0.0) {
            continue;
        }
        cuts_.Add({at, p.z, number});
        if (at.u < 0.0 || at.v < 0.0 || at.u > job_.sheet.width || at.v > job_.sheet.depth) {
            Tell(IssueKind::OffSheet, motion.line, "The cut leaves the sheet.", at);
        }
        bool isTooClose = false;
        outlines_.Near(at, [&](const PointField::Entry& mark) {
            isTooClose = isTooClose || std::hypot(mark.at.u - at.u, mark.at.v - at.v) < allowed;
        });
        if (isTooClose) {
            Tell(IssueKind::CutsPart, motion.line, "The cut goes into a finished part.", at);
        }
    }
}

void FlatChecker::FollowProgram() {
    bool wasCutting = false;
    int number = 0;
    for (const auto& motion : program_.motions) {
        const bool isCutting = IsCutting(motion);
        if (isCutting) {
            Follow(motion, number, !wasCutting);
        }
        wasCutting = isCutting;
        ++number;
    }
}

LoopReport FlatChecker::Look(const std::vector<Mark>& marks, bool isHole) const {
    const double reach = half_ + job_.tolerance;
    const double through = kind_ == MachineKind::Mill ? -job_.sheet.thickness + 0.001 : std::numeric_limits<double>::infinity();
    const double tab = isHole || job_.tabHeight <= 0.0 ? through : job_.tabHeight - job_.sheet.thickness + 0.01;
    LoopReport out;
    std::vector<bool> isOpen(marks.size(), false);
    for (std::size_t i = 0; i < marks.size(); ++i) {
        int first = kNever;
        cuts_.Near(marks[i].at, [&](const PointField::Entry& cut) {
            if (std::hypot(cut.at.u - marks[i].at.u, cut.at.v - marks[i].at.v) <= reach && cut.z <= tab) {
                first = std::min(first, cut.number);
            }
        });
        isOpen[i] = first == kNever;
        if (first != kNever) {
            out.isUntouched = false;
            out.freeAt = std::max(out.freeAt, first);
        }
    }
    // The cut is round, so inner corners stay a little filled. Such a stretch is short and has the corner in it.
    const auto start = std::find(isOpen.begin(), isOpen.end(), false) - isOpen.begin();
    const auto most = static_cast<std::size_t>(4.0 * job_.width / step_) + 2;
    std::size_t run = 0;
    bool hasCorner = false;
    for (std::size_t i = 1; i <= marks.size() && !out.isUntouched; ++i) {
        const std::size_t at = (static_cast<std::size_t>(start) + i) % marks.size();
        if (isOpen[at]) {
            ++run;
            hasCorner = hasCorner || marks[at].isInner;
            continue;
        }
        if (run > most || (run > 2 && !hasCorner)) {
            out.freeAt = kNever;
            out.gap = marks[(at + marks.size() - run) % marks.size()].at;
        }
        run = 0;
        hasCorner = false;
    }
    if (out.isUntouched) {
        out.freeAt = kNever;
        out.gap = marks.front().at;
    }
    return out;
}

void FlatChecker::CheckParts() {
    std::vector<std::vector<LoopReport>> reports;
    for (const auto& part : parts_) {
        auto& loops = reports.emplace_back();
        for (std::size_t i = 0; i < part.loops.size(); ++i) {
            loops.push_back(Look(part.loops[i], i > 0));
            const auto& report = loops.back();
            if (i > 0 && report.isUntouched) {
                Tell(IssueKind::NotCutOut, 0, "A hole is not cut, because it is too small for this cut.", report.gap, false);
            } else if (report.freeAt == kNever) {
                Tell(IssueKind::NotCutOut, 0, i > 0 ? "A hole is not cut all around." : "A part is not cut all around.", report.gap);
            } else if (i > 0 && loops.front().freeAt != kNever && report.freeAt > loops.front().freeAt) {
                Tell(IssueKind::CutTooEarly, program_.motions[static_cast<std::size_t>(loops.front().freeAt)].line,
                     "The part comes loose before its holes are cut.", report.gap);
            }
        }
    }
    const auto isIn = [](const Extent& a, const Vec2& p) { return p.u > a.min.u && p.u < a.max.u && p.v > a.min.v && p.v < a.max.v; };
    for (std::size_t outer = 0; outer < parts_.size(); ++outer) {
        for (std::size_t inner = 0; inner < parts_.size(); ++inner) {
            const auto& there = parts_[inner].extent;
            if (inner == outer || !isIn(parts_[outer].extent, there.min) || !isIn(parts_[outer].extent, there.max)) {
                continue;
            }
            for (std::size_t hole = 1; hole < parts_[outer].loops.size(); ++hole) {
                Extent around{parts_[outer].loops[hole].front().at, parts_[outer].loops[hole].front().at};
                for (const auto& mark : parts_[outer].loops[hole]) {
                    around.min = {std::min(around.min.u, mark.at.u), std::min(around.min.v, mark.at.v)};
                    around.max = {std::max(around.max.u, mark.at.u), std::max(around.max.v, mark.at.v)};
                }
                const int free = reports[outer][hole].freeAt;
                if (free != kNever && isIn(around, there.min) && isIn(around, there.max) && reports[inner].front().freeAt > free) {
                    Tell(IssueKind::CutTooEarly, program_.motions[static_cast<std::size_t>(free)].line,
                         "The waste comes loose before the part in it is cut.", there.min);
                }
            }
        }
    }
}

void FlatChecker::Run(FlatReview& review) {
    ReadOutlines();
    FollowProgram();
    CheckParts();
    review.issues.insert(review.issues.end(), issues_.begin(), issues_.end());
    review.cut = length_;
}

} // namespace

bool FlatReview::IsBlocked() const noexcept {
    return std::any_of(issues.begin(), issues.end(), [](const Issue& issue) { return issue.blocks; });
}

FlatReview ReviewFlatProgram(const std::string& text, const Machine& machine, const FlatJob& job) {
    const auto program = Read(text, machine);
    FlatReview out;
    out.issues = program.issues;
    out.seconds = program.seconds;
    out.starts = program.starts;
    FlatChecker(program, machine, job).Run(out);
    return out;
}

} // namespace spark3d::machining
