#include "spark3d/document/goal_seek.hpp"

#include "spark3d/document/body_materials.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <limits>
#include <optional>

namespace spark3d::document {

namespace {

constexpr int kMaxTries = 400;
constexpr double kMetWithin = 1.0e-4; // Of the value of the goal

std::string TextOf(double value) {
    std::array<char, 64> text{};
    const auto end = std::to_chars(text.data(), text.data() + text.size(), value);
    return {text.data(), end.ptr};
}

bool IsBest(const Goal& goal) {
    return goal.kind == GoalKind::Smallest || goal.kind == GoalKind::Largest;
}

/// The model at some sizes, as the search sees it. All in parts of 1, so that lengths and volumes compare.
struct Trial {
    std::vector<double> at;       // Of each size, from 0 at the least to 1 at the most
    std::vector<double> measured; // Of each goal
    double aim = 0.0;             // Of the goal that wants the smallest value
    std::vector<double> miss;     // Of the other goals. Above 0 is too much
    double merit = 0.0;           // The lower, the better
};

class Search {
public:
    Search(const ICommandSession& session, const GoalSearch& search, const std::function<bool(int)>& onTry)
        : session_(session), search_(search), onTry_(onTry) {}

    kernel::Result<GoalResult> Run() {
        using Out = kernel::Result<GoalResult>;
        const auto now = MeasureGoals(session_, search_);
        if (!now) {
            return Out::Failure(now.error);
        }
        for (std::size_t i = 0; i < search_.goals.size(); ++i) {
            const auto& goal = search_.goals[i];
            const double size = std::max(std::abs(now.value[i]), IsBest(goal) ? 0.0 : std::abs(goal.value));
            scale_.push_back(size > 1.0e-9 ? size : 1.0);
        }
        std::vector<double> start;
        for (const auto& size : search_.sizes) {
            start.push_back(std::clamp((size.value - size.least) / (size.most - size.least), 0.0, 1.0));
        }
        Descend(start);
        // A search only sees what lies downhill, so it begins again elsewhere when it is stuck.
        for (const double from : {0.5, 0.1, 0.9}) {
            if (!stopped_ && (!best_ || !IsMet(*best_))) {
                Descend(std::vector<double>(start.size(), from));
            }
        }
        if (!best_) {
            return Out::Failure(stopped_ ? "Stopped" : "The model can't be built with any of these sizes: " + problem_);
        }
        GoalResult out;
        for (std::size_t i = 0; i < best_->at.size(); ++i) {
            out.sizes.push_back(SizeAt(i, best_->at[i]));
        }
        out.measured = best_->measured;
        for (std::size_t i = 0; i < search_.goals.size(); ++i) {
            out.met.push_back(!IsTooFar(best_->miss[i], search_.goals[i]));
        }
        out.tries = tries_;
        return Out::Success(std::move(out));
    }

private:
    [[nodiscard]] double SizeAt(std::size_t i, double at) const {
        const auto& size = search_.sizes[i];
        return size.least + (size.most - size.least) * at;
    }
    static bool IsTooFar(double miss, const Goal& goal) {
        return !IsBest(goal) && (goal.kind == GoalKind::Reach ? std::abs(miss) : miss) > kMetWithin;
    }
    [[nodiscard]] bool IsMet(const Trial& t) const {
        for (std::size_t i = 0; i < t.miss.size(); ++i) {
            if (IsTooFar(t.miss[i], search_.goals[i])) {
                return false;
            }
        }
        return true;
    }

    /// Builds the model. Empty when that fails.
    std::optional<Trial> Try(std::vector<double> at) {
        if (stopped_ || tries_ >= kMaxTries) {
            stopped_ = true;
            return std::nullopt;
        }
        ++tries_;
        if (onTry_ && !onTry_(tries_)) {
            stopped_ = true;
            return std::nullopt;
        }
        const auto copy = session_.Copy();
        std::vector<double> values;
        for (std::size_t i = 0; i < at.size(); ++i) {
            values.push_back(SizeAt(i, at[i]));
        }
        if (const auto built = UseSizes(*copy, search_.sizes, values); !built.ok) {
            problem_ = built.error;
            return std::nullopt;
        }
        const auto measured = MeasureGoals(*copy, search_);
        if (!measured) {
            problem_ = measured.error;
            return std::nullopt;
        }
        Trial out{std::move(at), measured.value, 0.0, {}, 0.0};
        double missed = 0.0;
        for (std::size_t i = 0; i < out.measured.size(); ++i) {
            const auto& goal = search_.goals[i];
            const double part = out.measured[i] / scale_[i];
            const double wanted = goal.value / scale_[i];
            double miss = 0.0;
            switch (goal.kind) {
            case GoalKind::Reach:
            case GoalKind::AtMost: miss = part - wanted; break;
            case GoalKind::AtLeast: miss = wanted - part; break;
            case GoalKind::Smallest: out.aim = part; break;
            case GoalKind::Largest: out.aim = -part; break;
            }
            out.miss.push_back(miss);
            missed += goal.kind == GoalKind::Reach ? std::abs(miss) : std::max(miss, 0.0);
        }
        out.merit = out.aim + 50.0 * missed; // A limit counts for more than the best value.
        if (!best_ || out.merit < best_->merit) {
            best_ = out;
        }
        return out;
    }

    /// How everything changes with each size.
    struct Slopes {
        std::vector<double> aim;               // By size
        std::vector<std::vector<double>> miss; // By goal and size
    };
    std::optional<Slopes> SlopesAt(const Trial& t) {
        Slopes out;
        out.miss.assign(t.miss.size(), {});
        for (std::size_t i = 0; i < t.at.size(); ++i) {
            std::optional<Trial> beside;
            double step = 0.0;
            for (const double by : {1.0e-3, -1.0e-3, 1.0e-2, -1.0e-2}) {
                auto at = t.at;
                at[i] += by;
                if (at[i] >= 0.0 && at[i] <= 1.0) {
                    beside = Try(at);
                    if (beside) {
                        step = by;
                        break;
                    }
                }
            }
            if (!beside) {
                return std::nullopt;
            }
            out.aim.push_back((beside->aim - t.aim) / step);
            for (std::size_t g = 0; g < t.miss.size(); ++g) {
                out.miss[g].push_back((beside->miss[g] - t.miss[g]) / step);
            }
        }
        return out;
    }

    /// The best step within `reach` if everything changed evenly. Augmented Lagrangian: each round solves the
    /// problem without limits, one size after the other, and then leans harder on the limits that it broke.
    [[nodiscard]] std::vector<double> StepFrom(const Trial& t, const Slopes& s, double reach) const {
        const std::size_t sizes = t.at.size();
        std::vector<double> step(sizes, 0.0);
        std::vector<double> press(t.miss.size(), 0.0);
        constexpr double kStiff = 100.0;
        constexpr double kStay = 1.0e-3; // Of several ways, the shortest one
        const auto left = [&](std::size_t g) {
            double out = t.miss[g] + press[g] / kStiff;
            for (std::size_t i = 0; i < sizes; ++i) {
                out += s.miss[g][i] * step[i];
            }
            return out;
        };
        const auto counts = [&](std::size_t g, double value) {
            const auto kind = search_.goals[g].kind;
            return kind == GoalKind::Reach || (!IsBest(search_.goals[g]) && value > 0.0);
        };
        for (int round = 0; round < 60; ++round) {
            for (int pass = 0; pass < 60; ++pass) {
                double most = 0.0;
                for (std::size_t i = 0; i < sizes; ++i) {
                    double slope = s.aim[i] + kStay * step[i];
                    double bend = kStay;
                    for (std::size_t g = 0; g < t.miss.size(); ++g) {
                        if (const double value = left(g); counts(g, value)) {
                            slope += kStiff * value * s.miss[g][i];
                            bend += kStiff * s.miss[g][i] * s.miss[g][i];
                        }
                    }
                    const double to = std::clamp(step[i] - slope / bend, std::max(-reach, -t.at[i]), std::min(reach, 1.0 - t.at[i]));
                    most = std::max(most, std::abs(to - step[i]));
                    step[i] = to;
                }
                if (most < 1.0e-9) {
                    break;
                }
            }
            for (std::size_t g = 0; g < press.size(); ++g) {
                const double value = left(g);
                press[g] = counts(g, value) ? kStiff * value : 0.0;
            }
        }
        return step;
    }

    void Descend(const std::vector<double>& start) {
        auto here = Try(start);
        double reach = 0.25;
        while (here && !stopped_ && reach > 1.0e-6) {
            const bool aims = std::any_of(search_.goals.begin(), search_.goals.end(), IsBest);
            if (!aims && IsMet(*here)) {
                return;
            }
            const auto slopes = SlopesAt(*here);
            if (!slopes) {
                return;
            }
            const double before = here->merit;
            while (reach > 1.0e-6) {
                const auto step = StepFrom(*here, *slopes, reach);
                auto at = here->at;
                double length = 0.0;
                for (std::size_t i = 0; i < at.size(); ++i) {
                    at[i] = std::clamp(at[i] + step[i], 0.0, 1.0);
                    length = std::max(length, std::abs(step[i]));
                }
                if (length < 1.0e-7) {
                    return;
                }
                auto next = Try(std::move(at));
                if (next && next->merit >= here->merit && next->aim < here->aim) {
                    // Along a limit that is not straight, the step leaves it a little. This goes back to it.
                    auto back = *slopes;
                    std::fill(back.aim.begin(), back.aim.end(), 0.0);
                    const auto toLimit = StepFrom(*next, back, reach);
                    auto onto = next->at;
                    for (std::size_t i = 0; i < onto.size(); ++i) {
                        onto[i] = std::clamp(onto[i] + toLimit[i], 0.0, 1.0);
                    }
                    next = Try(std::move(onto));
                }
                if (next && next->merit < here->merit) {
                    here = next;
                    if (length > 0.9 * reach) {
                        reach = std::min(1.0, 2.0 * reach);
                    }
                    break;
                }
                reach = 0.3 * std::min(reach, length);
                if (stopped_) {
                    return;
                }
            }
            if (before - here->merit < 1.0e-7) {
                return;
            }
        }
    }

    const ICommandSession& session_;
    const GoalSearch& search_;
    const std::function<bool(int)>& onTry_;
    std::vector<double> scale_; // Of each goal
    std::optional<Trial> best_;
    std::string problem_;
    int tries_ = 0;
    bool stopped_ = false;
};

} // namespace

bool GoalResult::AllMet() const {
    return std::all_of(met.begin(), met.end(), [](bool each) { return each; });
}

kernel::Result<std::vector<double>> MeasureGoals(const ICommandSession& session, const GoalSearch& search) {
    using Out = kernel::Result<std::vector<double>>;
    std::vector<std::string> bodies;
    kernel::BoundingBox box;
    for (const auto& body : session.ListBodies()) {
        if (search.bodyId.empty() || body.id == search.bodyId) {
            const auto size = session.GetBodyBoundingBox(body.id);
            if (!size) {
                return Out::Failure(size.error);
            }
            if (bodies.empty()) {
                box = size.value;
            } else {
                const auto& other = size.value;
                box.min = {std::min(box.min.x, other.min.x), std::min(box.min.y, other.min.y), std::min(box.min.z, other.min.z)};
                box.max = {std::max(box.max.x, other.max.x), std::max(box.max.y, other.max.y), std::max(box.max.z, other.max.z)};
            }
            bodies.push_back(body.id);
        }
    }
    if (bodies.empty()) {
        return Out::Failure("There is no body to measure");
    }
    std::optional<MassReport> mass;
    std::vector<double> out;
    for (const auto& goal : search.goals) {
        const bool weighs = goal.measure == Measure::Mass || goal.measure == Measure::Volume || goal.measure == Measure::Area ||
                            goal.measure == Measure::CenterX || goal.measure == Measure::CenterY || goal.measure == Measure::CenterZ;
        if (weighs && !mass) {
            auto report = MassOf(session, bodies, search.densityOf ? search.densityOf : [](const std::string&) { return 1000.0; });
            if (!report) {
                return Out::Failure(report.error);
            }
            mass = std::move(report.value);
        }
        switch (goal.measure) {
        case Measure::Mass: out.push_back(mass->kg * 1000.0); break;
        case Measure::Volume: out.push_back(mass->volume); break;
        case Measure::Area: out.push_back(mass->area); break;
        case Measure::CenterX: out.push_back(mass->center.x); break;
        case Measure::CenterY: out.push_back(mass->center.y); break;
        case Measure::CenterZ: out.push_back(mass->center.z); break;
        case Measure::SizeX: out.push_back(box.max.x - box.min.x); break;
        case Measure::SizeY: out.push_back(box.max.y - box.min.y); break;
        case Measure::SizeZ: out.push_back(box.max.z - box.min.z); break;
        case Measure::Parameter: {
            const auto value = session.EvaluateFormula(goal.parameter);
            if (!value) {
                return Out::Failure(value.error);
            }
            out.push_back(value.value);
            break;
        }
        }
    }
    return Out::Success(std::move(out));
}

kernel::Result<GoalResult> FindSizes(const ICommandSession& session, const GoalSearch& search, const std::function<bool(int)>& onTry) {
    using Out = kernel::Result<GoalResult>;
    if (search.sizes.empty()) {
        return Out::Failure("Choose at least one size that may change");
    }
    if (search.sizes.size() > 8) {
        return Out::Failure("Choose at most 8 sizes");
    }
    if (search.goals.empty()) {
        return Out::Failure("Add a goal");
    }
    if (std::count_if(search.goals.begin(), search.goals.end(), IsBest) > 1) {
        return Out::Failure("Only one goal can be the smallest or the largest value. Give the others a limit");
    }
    for (const auto& size : search.sizes) {
        if (!std::isfinite(size.least) || !std::isfinite(size.most) || size.most - size.least < 1.0e-9) {
            return Out::Failure("The largest value of a size must lie above its smallest one");
        }
    }
    return Search(session, search, onTry).Run();
}

CommandResult UseSizes(ICommandSession& session, const std::vector<FreeSize>& sizes, const std::vector<double>& values) {
    ParameterChange change;
    for (std::size_t i = 0; i < sizes.size() && i < values.size(); ++i) {
        const std::string text = TextOf(values[i]);
        if (sizes[i].featureId.empty()) {
            change.parameters.push_back({sizes[i].parameter, text});
        } else {
            change.links.push_back({sizes[i].featureId, sizes[i].parameter, text});
        }
    }
    return session.ChangeParameters(change);
}

} // namespace spark3d::document
