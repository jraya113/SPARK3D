#include "detail_parts.hpp"

#include "part_shape.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/plain_text.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace spark3d::bim {

namespace {

constexpr double kMm = 1000.0; // In a meter
constexpr std::size_t kMostBars = 5000; // In one part

std::string Size(double millimeters) {
    return NumberText(std::round(millimeters * 10.0) / 10.0) + " mm";
}

class BarMaker {
public:
    BarMaker(const IfcElement& part, const Reinforcement& wanted) : part_(part), wanted_(wanted), cover_(wanted.cover / kMm), bar_(wanted.bar / kMm), tie_(wanted.stirrup / kMm) {}

    std::vector<IfcElement> Run() {
        if (part_.type == IfcElementType::Slab || part_.type == IfcElementType::Footing) {
            Mats();
        } else if (const auto run = StraightOf(part_, false)) {
            Cage(*run);
        }
        return std::move(out_);
    }

private:
    void Add(std::vector<Vec3> line, double diameter, const char* name) {
        if (out_.size() > kMostBars) {
            return;
        }
        auto bar = DetailOf(part_, IfcElementType::Rebar, kReinforcement, std::string(name) + " " + Size(diameter * kMm), "Reinforcing Steel");
        PartForm form;
        form.line = std::move(line);
        form.width = form.height = diameter;
        SetForm(bar, std::move(form));
        out_.push_back(std::move(bar));
    }

    /// Bars along the part with stirrups around them
    void Cage(const StraightPart& run) {
        const auto at = [&](double along, double u, double v) {
            const auto& f = run.frame;
            return Vec3{f.start.x + f.along.x * along + f.side.x * u + f.up.x * v, f.start.y + f.along.y * along + f.side.y * u + f.up.y * v,
                        f.start.z + f.along.z * along + f.side.z * u + f.up.z * v};
        };
        const double u = run.width * 0.5 - cover_ - tie_ - bar_ * 0.5;
        const double v = run.height * 0.5 - cover_ - tie_ - bar_ * 0.5;
        const double from = cover_;
        const double to = run.frame.length - cover_;
        if (u <= 0.0 || v <= 0.0 || to - from < 0.1) {
            return;
        }
        const auto along = [&](double x, double y) { Add({at(from, x, y), at(to, x, y)}, bar_, "Bar"); };
        const auto row = [&](int count, double y) {
            for (int i = 0; i < count; ++i) {
                along(count == 1 ? 0.0 : -u + 2.0 * u * i / (count - 1), y);
            }
        };
        if (part_.type == IfcElementType::Column) {
            row(std::max(2, wanted_.bottom), -v);
            row(std::max(2, wanted_.bottom), v);
            for (int i = 1; i + 1 < wanted_.top; ++i) { // The corners are there already.
                const double y = -v + 2.0 * v * i / (wanted_.top - 1);
                along(-u, y);
                along(u, y);
            }
        } else {
            row(wanted_.bottom, -v);
            row(wanted_.top, v);
        }
        if (tie_ <= 0.0) {
            return;
        }
        const double x = u + (bar_ + tie_) * 0.5;
        const double y = v + (bar_ + tie_) * 0.5;
        const double lap = std::min(x * 0.9, 10.0 * tie_);
        const int count = std::max(1, static_cast<int>(std::ceil((to - from - tie_) / (wanted_.spacing / kMm) - 1e-9)));
        for (int i = 0; i <= count; ++i) {
            const double s = from + tie_ * 0.5 + (to - from - tie_) * i / count;
            Add({at(s, 0, y), at(s, -x, y), at(s, -x, -y), at(s, x, -y), at(s, x, y), at(s, 0, y), at(s, -lap, y)}, tie_, "Stirrup");
        }
    }

    /// Bars along X and Y at the bottom, and at the top when wanted
    void Mats() {
        const auto form = FormOf(part_);
        if (!form || form->outline.empty()) {
            return;
        }
        const double bottom = part_.bounds.min.z + cover_ + bar_ * 0.5;
        const double top = part_.bounds.max.z - cover_ - bar_ * 0.5;
        if (top - bottom < bar_) {
            return;
        }
        Mat(form->outline, bottom, bottom + bar_);
        if (wanted_.top > 0 && top - bottom > 3.0 * bar_) {
            Mat(form->outline, top - bar_, top);
        }
    }

    void Mat(const std::vector<std::vector<Vec3>>& edges, double alongX, double alongY) {
        for (const bool isX : {true, false}) {
            const auto across = [&](const Vec3& p) { return isX ? p.y : p.x; };
            const auto along = [&](const Vec3& p) { return isX ? p.x : p.y; };
            const auto [low, high] = std::minmax_element(edges.front().begin(), edges.front().end(), [&](const Vec3& a, const Vec3& b) { return across(a) < across(b); });
            const double first = across(*low) + cover_ + bar_ * 0.5;
            const double last = across(*high) - cover_ - bar_ * 0.5;
            const int count = std::min(static_cast<int>(kMostBars), std::max(1, static_cast<int>(std::ceil((last - first) / (wanted_.spacing / kMm) - 1e-9))));
            for (int i = 0; last > first && i <= count; ++i) {
                const double at = first + (last - first) * i / count;
                std::vector<double> cuts;
                for (const auto& loop : edges) {
                    for (std::size_t k = 0; k < loop.size(); ++k) {
                        const Vec3& a = loop[k];
                        const Vec3& b = loop[(k + 1) % loop.size()];
                        if ((across(a) > at) != (across(b) > at)) {
                            cuts.push_back(along(a) + (along(b) - along(a)) * (at - across(a)) / (across(b) - across(a)));
                        }
                    }
                }
                std::sort(cuts.begin(), cuts.end());
                for (std::size_t k = 0; k + 1 < cuts.size(); k += 2) {
                    const double from = cuts[k] + cover_;
                    const double to = cuts[k + 1] - cover_;
                    if (to - from > 0.1) {
                        Add(isX ? std::vector<Vec3>{{from, at, alongX}, {to, at, alongX}} : std::vector<Vec3>{{at, from, alongY}, {at, to, alongY}}, bar_, "Bar");
                    }
                }
            }
        }
    }

    const IfcElement& part_;
    const Reinforcement& wanted_;
    double cover_;
    double bar_;
    double tie_;
    std::vector<IfcElement> out_;
};

std::string ProblemOf(const Reinforcement& r) {
    const bool isGood = r.bar >= 4.0 && r.bar <= 60.0 && r.stirrup >= 0.0 && r.stirrup <= 30.0 && r.spacing >= 30.0 && r.cover >= 5.0 && r.cover <= 500.0 && r.bottom >= 0 &&
                        r.top >= 0 && r.bottom <= 40 && r.top <= 40;
    return isGood ? std::string() : "The reinforcement needs bars of 4 to 60 mm that are at least 30 mm apart.";
}

std::string TextOf(const Reinforcement& r) {
    return "bar=" + NumberText(r.bar) + " bottom=" + std::to_string(r.bottom) + " top=" + std::to_string(r.top) + " stirrup=" + NumberText(r.stirrup) + " spacing=" + NumberText(r.spacing) +
           " cover=" + NumberText(r.cover);
}

} // namespace

bool TakesReinforcement(const IfcElement& part) {
    if (part.type == IfcElementType::Slab || part.type == IfcElementType::Footing) {
        const auto form = FormOf(part);
        return form && !form->outline.empty();
    }
    return (part.type == IfcElementType::Beam || part.type == IfcElementType::Column) && StraightOf(part, false);
}

std::optional<Reinforcement> ReinforcementOf(const IfcElement& part) {
    const auto found = part.properties.find(kReinforcement);
    if (found == part.properties.end()) {
        return std::nullopt;
    }
    auto values = ValuesFrom(found->second);
    const auto whole = [&](const char* key) { return static_cast<int>(std::clamp(values[key], 0.0, 1000.0)); };
    Reinforcement out{values["bar"], whole("bottom"), whole("top"), values["stirrup"], values["spacing"], values["cover"]};
    return ProblemOf(out).empty() ? std::optional(out) : std::nullopt;
}

std::vector<IfcElement> BarsOf(const IfcElement& part, const Reinforcement& wanted) {
    return BarMaker(part, wanted).Run();
}

Result<bool> Reinforce(IfcDocument& building, const std::vector<std::string>& ids, const std::optional<Reinforcement>& wanted) {
    using Answer = Result<bool>;
    if (wanted && !ProblemOf(*wanted).empty()) {
        return Answer::Failure(ProblemOf(*wanted));
    }
    IfcDocument trial = building;
    for (const auto& id : ids) {
        auto part = trial.FindElement(id);
        if (!part) {
            return Answer::Failure("This part is no longer in the building.");
        }
        if (!wanted) {
            part->properties.erase(kReinforcement);
            trial.UpdateElement(*part);
            continue;
        }
        if (!TakesReinforcement(*part)) {
            return Answer::Failure(part->name + " can't be reinforced. Choose floors, footings, and beams and columns with a rectangular section.");
        }
        const auto bars = BarsOf(*part, *wanted);
        if (bars.empty()) {
            return Answer::Failure(part->name + " is too thin for these bars and their cover.");
        }
        if (bars.size() > kMostBars) {
            return Answer::Failure(part->name + " would get more than " + std::to_string(kMostBars) + " bars. Put them further apart.");
        }
        part->properties[kReinforcement] = TextOf(*wanted);
        trial.UpdateElement(*part);
    }
    UpdateDetails(trial);
    building = std::move(trial);
    return Answer::Success(true);
}

} // namespace spark3d::bim
