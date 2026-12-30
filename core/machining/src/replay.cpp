#include "spark3d/machining/replay.hpp"

#include "spark3d/machining/mill_check.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::machining {

namespace {

using kernel::Vec3;

constexpr std::size_t kShownFields = 90'000;
constexpr double kKeptBlocks = 40.0;
constexpr double kRoundBelow = 0.8; // Cosine of the angle between triangles that look like one round face

/// The same material on fewer places
Stock Coarser(const Stock& stock) {
    const auto& fine = stock.grid;
    if (fine.Count() <= kShownFields) {
        return stock;
    }
    const double times = std::sqrt(static_cast<double>(fine.Count()) / static_cast<double>(kShownFields));
    Stock out;
    out.grid = fine;
    out.grid.columns = std::max(1, static_cast<int>(fine.columns / times));
    out.grid.rows = std::max(1, static_cast<int>(fine.rows / times));
    out.grid.stepX = fine.stepX * fine.columns / out.grid.columns;
    out.grid.stepY = fine.stepY * fine.rows / out.grid.rows;
    out.top.reserve(out.grid.Count());
    out.bottom.reserve(out.grid.Count());
    for (int row = 0; row < out.grid.rows; ++row) {
        const int from = std::min(fine.rows - 1, static_cast<int>((row + 0.5) * out.grid.stepY / fine.stepY));
        for (int column = 0; column < out.grid.columns; ++column) {
            const auto at = fine.At(std::min(fine.columns - 1, static_cast<int>((column + 0.5) * out.grid.stepX / fine.stepX)), from);
            out.top.push_back(stock.top[at]);
            out.bottom.push_back(stock.bottom[at]);
        }
    }
    return out;
}

Vec3 NormalOf(const kernel::Triangles& mesh, const std::array<std::uint32_t, 3>& corners) {
    const Vec3& a = mesh.points[corners[0]];
    const Vec3& b = mesh.points[corners[1]];
    const Vec3& c = mesh.points[corners[2]];
    const Vec3 u{b.x - a.x, b.y - a.y, b.z - a.z};
    const Vec3 v{c.x - a.x, c.y - a.y, c.z - a.z};
    return {u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x};
}

double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

} // namespace

ProgramTimes::ProgramTimes(const std::vector<ProgramFile>& files, const Machine& machine) {
    const double rapid = machine.rapid > 0.0 ? machine.rapid : 3000.0;
    for (std::size_t file = 0; file < files.size(); ++file) {
        programs_.push_back(Read(files[file].text, machine));
        onlyTool_.push_back(files[file].tools.size() == 1 ? files[file].tools.front() : 0);
        const auto& motions = programs_.back().motions;
        for (std::size_t i = 0; i < motions.size(); ++i) {
            const double feed = motions[i].rapid || !(motions[i].feed > 0.0) ? rapid : motions[i].feed;
            seconds_ += motions[i].Length() / feed * 60.0;
            steps_.push_back({file, i, seconds_});
        }
    }
}

std::size_t ProgramTimes::StepAt(double seconds) const {
    const auto found = std::lower_bound(steps_.begin(), steps_.end(), seconds, [](const Step& step, double at) { return step.end < at; });
    return std::min(static_cast<std::size_t>(found - steps_.begin()), steps_.size() - 1);
}

ProgramTimes::Place ProgramTimes::At(double seconds) const {
    if (steps_.empty()) {
        return {};
    }
    const std::size_t at = StepAt(seconds);
    const auto& step = steps_[at];
    const auto& motion = programs_[step.file].motions[step.motion];
    const double start = StartOf(at);
    const double part = step.end > start ? std::clamp((seconds - start) / (step.end - start), 0.0, 1.0) : 1.0;
    return {step.file, step.motion, motion.line, motion.tool != 0 ? motion.tool : onlyTool_[step.file], motion.rapid, motion.At(part)};
}

double ProgramTimes::TimeOf(std::size_t file, int line) const {
    double out = 0.0;
    for (const auto& step : steps_) {
        if (step.file > file || (step.file == file && programs_[file].motions[step.motion].line > line)) {
            break;
        }
        out = step.end;
    }
    return out;
}

std::vector<std::vector<Vec3>> ProgramTimes::Cuts(double from, double to) const {
    std::vector<std::vector<Vec3>> out;
    if (steps_.empty() || !(to > from)) {
        return out;
    }
    bool goesOn = false;
    for (std::size_t i = StepAt(from); i < steps_.size() && StartOf(i) < to; ++i) {
        const auto& motion = programs_[steps_[i].file].motions[steps_[i].motion];
        if (motion.rapid || !motion.on) {
            goesOn = false;
            continue;
        }
        const double start = StartOf(i);
        const double length = steps_[i].end - start;
        const double first = length > 0.0 ? std::clamp((from - start) / length, 0.0, 1.0) : 0.0;
        const double last = length > 0.0 ? std::clamp((to - start) / length, 0.0, 1.0) : 1.0;
        if (!goesOn) {
            out.push_back({motion.At(first)});
        }
        goesOn = true;
        const int pieces = std::max(1, static_cast<int>(std::ceil(std::abs(motion.turn) * (last - first) / (std::numbers::pi / 24.0))));
        for (int piece = 1; piece <= pieces; ++piece) {
            out.back().push_back(motion.At(first + (last - first) * piece / pieces));
        }
    }
    return out;
}

BlockReplay::BlockReplay(const ProgramTimes& times, const std::vector<ProgramFile>& files, const Stock& before, std::vector<Tool> tools,
                         const std::atomic<bool>* cancel)
    : times_(times) {
    kept_.push_back({0, 0, Coarser(before)});
    const double every = times.Seconds() / kKeptBlocks;
    for (std::size_t file = 0; file < files.size() && file < times.Programs().size(); ++file) {
        auto& own = tools_.emplace_back(tools);
        std::erase_if(own, [&](const Tool& tool) {
            return std::find(files[file].tools.begin(), files[file].tools.end(), tool.number) == files[file].tools.end();
        });
        if (file > 0) {
            kept_.push_back({file, 0, kept_.back().block});
        }
        const auto& motions = times.Programs()[file].motions;
        double since = 0.0;
        for (std::size_t i = 0; i < motions.size(); ++i) {
            if (motions[i].feed > 0.0 && !motions[i].rapid) {
                since += motions[i].Length() / motions[i].feed * 60.0;
            }
            if (since >= every || i + 1 == motions.size()) {
                since = 0.0;
                auto block = GoOn(kept_.back(), i + 1, cancel);
                kept_.push_back({file, i + 1, std::move(block)});
            }
            if (cancel != nullptr && *cancel) {
                return;
            }
        }
    }
}

Stock BlockReplay::GoOn(const Kept& from, std::size_t motion, const std::atomic<bool>* cancel) const {
    if (motion <= from.motion) {
        return from.block;
    }
    const auto& all = times_.Programs()[from.file].motions;
    Program piece;
    piece.motions.assign(all.begin() + static_cast<std::ptrdiff_t>(from.motion), all.begin() + static_cast<std::ptrdiff_t>(motion));
    MillJob job;
    job.stock = from.block;
    job.tools = tools_[from.file];
    job.lowest = -1.0e6;
    MillSimulation simulation(std::move(job));
    simulation.AdvanceTo(piece, piece.motions.size(), cancel);
    return simulation.Block();
}

Stock BlockReplay::At(double seconds) const {
    if (times_.Seconds() <= 0.0 || seconds <= 0.0) {
        return kept_.front().block;
    }
    const auto place = times_.At(seconds);
    const auto after = std::upper_bound(kept_.begin(), kept_.end(), place, [](const ProgramTimes::Place& p, const Kept& kept) {
        return p.file != kept.file ? p.file < kept.file : p.motion < kept.motion;
    });
    const auto& from = *(after == kept_.begin() ? after : after - 1);
    if (from.file != place.file) {
        return from.block;
    }
    // The move that goes on now, up to where the tool is
    const auto& motion = times_.Programs()[place.file].motions[place.motion];
    Kept now{place.file, place.motion, GoOn(from, place.motion, nullptr)};
    Program last;
    last.motions = {motion};
    last.motions[0].to = place.tip;
    if (motion.turn != 0.0) {
        const auto angle = [&](const Vec3& p) { return std::atan2(p.y - motion.center.v, p.x - motion.center.u); };
        double turn = std::remainder(angle(place.tip) - angle(motion.from), 2.0 * std::numbers::pi);
        if (motion.turn > 0.0 && turn < 0.0) {
            turn += 2.0 * std::numbers::pi;
        } else if (motion.turn < 0.0 && turn > 0.0) {
            turn -= 2.0 * std::numbers::pi;
        }
        last.motions[0].turn = seconds >= times_.Seconds() ? motion.turn : turn;
    }
    MillJob job;
    job.stock = std::move(now.block);
    job.tools = tools_[place.file];
    job.lowest = -1.0e6;
    MillSimulation simulation(std::move(job));
    simulation.AdvanceTo(last, 1);
    return simulation.Block();
}

ShadedTriangles Shaded(const kernel::Triangles& mesh) {
    std::vector<Vec3> across(mesh.corners.size());
    std::vector<std::vector<std::uint32_t>> around(mesh.points.size());
    for (std::size_t i = 0; i < mesh.corners.size(); ++i) {
        across[i] = NormalOf(mesh, mesh.corners[i]);
        for (const auto corner : mesh.corners[i]) {
            around[corner].push_back(static_cast<std::uint32_t>(i));
        }
    }
    ShadedTriangles out;
    out.points.reserve(3 * mesh.corners.size());
    out.normals.reserve(3 * mesh.corners.size());
    for (std::size_t i = 0; i < mesh.corners.size(); ++i) {
        const Vec3& own = across[i];
        const double length = std::sqrt(Dot(own, own));
        for (const auto corner : mesh.corners[i]) {
            Vec3 sum{};
            for (const auto other : around[corner]) {
                const Vec3& n = across[other];
                if (Dot(own, n) >= kRoundBelow * length * std::sqrt(Dot(n, n))) {
                    sum = {sum.x + n.x, sum.y + n.y, sum.z + n.z};
                }
            }
            const double size = std::max(1.0e-30, std::sqrt(Dot(sum, sum)));
            const Vec3& p = mesh.points[corner];
            out.points.push_back({static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)});
            out.normals.push_back({static_cast<float>(sum.x / size), static_cast<float>(sum.y / size), static_cast<float>(sum.z / size)});
        }
    }
    return out;
}

} // namespace spark3d::machining
