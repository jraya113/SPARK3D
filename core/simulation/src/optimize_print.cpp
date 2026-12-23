#include "spark3d/simulation/optimize_print.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"
#include "vec.hpp"

#include <algorithm>
#include <cmath>
#include <future>
#include <limits>
#include <string>
#include <utility>

namespace spark3d::simulation {

namespace {

constexpr double kLeftOut = 0.005; // Of the places, the most loaded ones
constexpr double kWallLine = 0.45; // mm, the width of one more line in the wall

/// The value that all but the few largest ones stay below.
double AlmostHighest(std::vector<double>& values) {
    if (values.empty()) {
        return 0.0;
    }
    const auto place = values.begin() + static_cast<std::ptrdiff_t>((1.0 - kLeftOut) * static_cast<double>(values.size() - 1));
    std::nth_element(values.begin(), place, values.end());
    return *place;
}

} // namespace

double PrintSafety(const StudyResult& result) {
    std::vector<double> uses;
    if (!result.steps.empty() && result.steps.front().use.size() == result.steps.front().layerUse.size()) {
        const auto& step = result.steps.front();
        uses.reserve(step.use.size());
        for (std::size_t i = 0; i < step.use.size(); ++i) {
            uses.push_back(std::max(step.use[i], step.layerUse[i]));
        }
    }
    const double most = AlmostHighest(uses);
    return most > 0.0 ? std::min(kMaxSafety, 1.0 / most) : kMaxSafety;
}

kernel::Result<Reinforced> ReinforceInfill(const RunRequest& given, const ReinforceOptions& options) {
    using Out = kernel::Result<Reinforced>;
    RunRequest request = given;
    auto& printing = request.study.printing;
    if (request.study.kind != StudyKind::Stress || !printing.on || printing.IsSolid()) {
        return Out::Failure("Only a stress study of a printed part with infill can be reinforced. Set the infill below 100 % in 3D Printing");
    }
    if (!(request.study.material.yieldMPa > 0.0)) {
        return Out::Failure("The strength of " + request.study.material.name + " is not known. Type it in Study Material, or choose another material");
    }
    const double densest = std::clamp(options.densest, 0.05, 0.9);
    if (densest < printing.infill + 0.05) {
        return Out::Failure("The densest infill must be higher than the infill of the part");
    }
    const auto box = kernel::KernelAdapter::ComputeBoundingBox(request.shape);
    if (!box) {
        return Out::Failure(box.error);
    }
    printing.denser = {};
    const auto solve = [](RunRequest changed) { return RunStudy(changed); };
    if (options.onRound) {
        options.onRound(0, options.mostRounds);
    }
    auto first = solve(request);
    if (!first) {
        return Out::Failure(first.error);
    }
    Reinforced out;
    out.result = std::move(first.value);
    out.massBefore = out.result.massKg;
    out.safetyBefore = PrintSafety(out.result);
    out.safetyAfter = out.safetyBefore;
    double mean = printing.infill; // Of the whole infill
    for (int round = 1; round <= options.mostRounds && out.safetyAfter < options.safety; ++round) {
        if (options.onRound) {
            options.onRound(round, options.mostRounds);
        }
        // Tries both ways at the same time, and goes on with the one that gains more for its weight.
        std::vector<std::future<kernel::Result<StudyResult>>> tries;
        std::vector<double> means;
        if (mean < 0.98 * densest && !out.result.infill.empty()) {
            RunRequest changed = request;
            means.push_back(std::min(densest, mean * std::clamp(options.safety / out.safetyAfter, 1.15, 1.6)));
            auto plan = EmptyPlan(box.value, printing.infill, densest);
            Reinforce(plan, out.result.infill, printing.infill, means.back());
            changed.study.printing.denser = std::move(plan);
            tries.push_back(std::async(std::launch::async, solve, std::move(changed)));
        }
        if (options.thickerWalls && !out.result.infill.empty()) {
            RunRequest changed = request;
            means.push_back(mean);
            changed.study.printing.wall += kWallLine;
            changed.study.printing.topAndBottom += kWallLine;
            tries.push_back(std::async(std::launch::async, solve, std::move(changed)));
        }
        double best = 0.0;
        std::string error;
        bool found = false;
        StudyResult next;
        for (std::size_t i = 0; i < tries.size(); ++i) {
            auto tried = tries[i].get();
            if (!tried) {
                error = tried.error;
                continue;
            }
            const double gain = PrintSafety(tried.value) - out.safetyAfter;
            const double worth = gain / std::max(1.0e-9, tried.value.massKg - out.result.massKg);
            if (gain > 0.0 && worth > best) {
                best = worth;
                found = true;
                mean = means[i];
                next = std::move(tried.value);
            }
        }
        if (request.cancel && request.cancel->load()) {
            return Out::Failure({});
        }
        if (!found) {
            if (!error.empty()) {
                return Out::Failure(error);
            }
            break; // Nothing helps any more.
        }
        out.result = std::move(next);
        out.safetyAfter = PrintSafety(out.result);
        request.study = out.result.study;
    }
    return Out::Success(std::move(out));
}

std::vector<PrintDirection> RankDirections(const StudyResult& result, const kernel::Shape& shape) {
    std::vector<PrintDirection> out;
    if (result.steps.empty() || result.steps.front().stress.empty()) {
        return out;
    }
    const auto& printing = result.study.printing;
    const double strength = result.study.material.yieldMPa;
    // Every flat face can lie on the bed. Faces that look the same way do so together.
    std::vector<std::pair<Vec3, Vec3>> faces; // The normal, and a point
    std::vector<double> areas;
    for (const auto& face : kernel::KernelAdapter::EnumerateFaces(shape)) {
        if (face.surfaceType == kernel::FaceSurfaceType::Plane && Length(face.normal) > 0.5) {
            faces.emplace_back(Unit(face.normal), face.centroid);
            areas.push_back(face.area);
        }
    }
    const auto& nodes = result.mesh.nodes;
    for (std::size_t i = 0; i < faces.size(); ++i) {
        const Vec3 up = Times(faces[i].first, -1.0);
        double low = std::numeric_limits<double>::max();
        double high = std::numeric_limits<double>::lowest();
        for (const auto& p : nodes) {
            const double level = Dot(p, up);
            low = std::min(low, level);
            high = std::max(high, level);
        }
        const double slack = 1.0e-3 * std::max(1.0, high - low);
        const auto lies = [&](std::size_t f) { return Dot(faces[f].first, up) < -0.9999 && Dot(faces[f].second, up) < low + slack; };
        if (!lies(i) || std::any_of(out.begin(), out.end(), [&up](const PrintDirection& d) { return Dot(d.up, up) > 0.9999; })) {
            continue; // Not the lowest face, or known already
        }
        PrintDirection direction{up, 0.0, high - low, 0.0};
        for (std::size_t f = 0; f < faces.size(); ++f) {
            direction.onBed += lies(f) ? areas[f] : 0.0;
        }
        std::vector<double> uses;
        uses.reserve(result.steps.front().stress.size());
        for (const auto& s : result.steps.front().stress) {
            const Vec3 pull{s[0] * up.x + s[3] * up.y + s[5] * up.z, s[3] * up.x + s[1] * up.y + s[4] * up.z,
                            s[5] * up.x + s[4] * up.y + s[2] * up.z};
            const double apart = Dot(pull, up);
            const double slide = Length(Minus(pull, Times(up, apart)));
            uses.push_back(std::hypot(std::max(0.0, apart) / printing.layerStrength, slide / printing.layerShear));
        }
        direction.layerUse = strength > 0.0 ? AlmostHighest(uses) / strength : 0.0;
        out.push_back(direction);
    }
    // Among equally strong ones, a low part with much of it on the bed prints best.
    std::stable_sort(out.begin(), out.end(), [](const PrintDirection& a, const PrintDirection& b) {
        const auto step = [](double use) { return std::lround(50.0 * use); };
        return step(a.layerUse) != step(b.layerUse) ? a.layerUse < b.layerUse : a.height < b.height;
    });
    return out;
}

} // namespace spark3d::simulation
