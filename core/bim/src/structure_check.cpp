#include "spark3d/bim/structure_check.hpp"

#include "structure_model.hpp"

#include "spark3d/bim/part_amounts.hpp"
#include "spark3d/constants/physical_constants.hpp"
#include "spark3d/materials/material_library.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <numbers>
#include <utility>

namespace spark3d::bim {

namespace {

constexpr double kGravity = constants::kRoundedGravity;
constexpr double kKilo = 1000.0;

/// How much of the weight, the use of the floors and the wind
using Factors = std::array<double, 3>;

std::vector<Factors> CombinationsOf(LoadRules rules, bool hasWind) {
    std::vector<Factors> out = rules == LoadRules::Eurocode ? std::vector<Factors>{{1.35, 1.5, 0.0}, {1.35, 0.0, 0.0}} : std::vector<Factors>{{1.2, 1.6, 0.0}, {1.4, 0.0, 0.0}};
    for (const double way : hasWind ? std::vector{1.0, -1.0} : std::vector<double>{}) {
        if (rules == LoadRules::Eurocode) {
            out.insert(out.end(), {{1.35, 1.5, 0.9 * way}, {1.35, 1.05, 1.5 * way}, {1.0, 0.0, 1.5 * way}});
        } else {
            out.insert(out.end(), {{1.2, 1.0, way}, {0.9, 0.0, way}});
        }
    }
    return out;
}

/// How much of the strength is left when a part can buckle: EN 1993-1-1, curve c
double BucklingShare(double lengthM, const SectionValues& section, double e, double strengthPa) {
    const double least = section.Least();
    if (!(least > 0.0)) {
        return 1.0;
    }
    const double critical = std::numbers::pi * std::numbers::pi * e * least / (lengthM * lengthM);
    const double slenderness = std::sqrt(section.area * strengthPa / critical);
    if (slenderness <= 0.2) {
        return 1.0;
    }
    const double phi = 0.5 * (1.0 + 0.49 * (slenderness - 0.2) + slenderness * slenderness);
    return std::min(1.0, 1.0 / (phi + std::sqrt(phi * phi - slenderness * slenderness)));
}

std::string SectionName(const StructureMember& member) {
    if (member.part->form && !member.part->form->section.IsEmpty()) {
        return member.part->form->section.name;
    }
    return std::to_string(std::lround(member.width * kKilo)) + " x " + std::to_string(std::lround(member.height * kKilo)) + " mm";
}

class Checker {
public:
    Checker(const IfcDocument& building, const StructureLoads& loads) : building_(building), loads_(loads), model_(ModelOf(building, loads)) {}

    Result<StructureCheck> Run() {
        using Answer = Result<StructureCheck>;
        if (model_.members.empty()) {
            return Answer::Failure("The building has no beams or columns that can be calculated.");
        }
        const auto cases = LoadsOf();
        auto solved = SolveFrame(model_.nodes, model_.bars, cases);
        if (!solved) {
            const bool isLoose = solved.error.find("freely") != std::string::npos;
            return Answer::Failure(solved.error + (isLoose ? " Join the beams rigidly, fix the feet of the columns, or add braces. An end that carries nothing has to touch a beam, a column or a wall." : ""));
        }
        answers_ = std::move(solved.value);
        combinations_ = CombinationsOf(loads_.rules, loads_.windKn > 0.0);
        for (const auto& member : model_.members) {
            if (!member.pieces.empty()) {
                out_.members.push_back(CheckOf(member));
            }
        }
        const auto order = [](const MemberCheck& each) { return std::max(each.use.value_or(0.0), each.mostSagMm > 0.0 ? each.sagMm / each.mostSagMm : 0.0); };
        std::stable_sort(out_.members.begin(), out_.members.end(), [&](const auto& a, const auto& b) { return order(a) > order(b); });
        AddSupports();
        out_.notes = model_.notes;
        return Answer::Success(std::move(out_));
    }

private:
    /// Their weight, the use of the floors, and the wind
    std::vector<FrameLoad> LoadsOf() {
        const auto floors = FloorLoadsOf(building_, model_, loads_.floorKpa * kKilo);
        std::vector<FrameLoad> out(3);
        out[0].bars.resize(model_.bars.size());
        out[1].bars.resize(model_.bars.size());
        double weight = floors.weightN;
        for (std::size_t i = 0; i < model_.bars.size(); ++i) {
            const auto& bar = model_.bars[i];
            const Vec3& a = model_.nodes[bar.from].at;
            const Vec3& b = model_.nodes[bar.to].at;
            const double own = bar.section.area * FactorsOf(model_.members[model_.memberOf[i]].part->materialName).densityKgM3 * kGravity;
            weight += own * std::hypot(b.x - a.x, b.y - a.y, b.z - a.z);
            out[0].bars[i].z = -own - floors.weight[i];
            out[1].bars[i].z = -floors.use[i];
        }
        out_.weightKn = weight / kKilo;
        out_.floorKn = floors.useN / kKilo;
        out_.onWallsKn = floors.onWallsN / kKilo;
        out[2].nodes = WindOf();
        return out;
    }

    /// Spread evenly over the places where columns meet beams or end
    std::vector<Six> WindOf() const {
        std::vector<Six> out(model_.nodes.size());
        std::vector<std::size_t> pushed;
        for (const auto& member : model_.members) {
            for (std::size_t i = 1; member.isColumn && i < member.joints.size(); ++i) {
                const std::size_t node = member.joints[i];
                const bool isShort = i + 1 == member.joints.size() && model_.meeting[node].size() == 1 && i > 1; // It ends a little above its beam.
                if (!model_.nodes[node].isHeld[0] && !isShort && std::find(pushed.begin(), pushed.end(), node) == pushed.end()) {
                    pushed.push_back(node);
                }
            }
        }
        for (const std::size_t node : pushed) {
            out[node][loads_.windAlongY ? 1 : 0] = loads_.windKn * kKilo / static_cast<double>(pushed.size());
        }
        return out;
    }

    [[nodiscard]] Vec3 MoveOf(std::size_t node, double wind) const {
        Vec3 out{};
        for (std::size_t i = 0; i < 3; ++i) {
            const auto& move = answers_[i].moves[node];
            const double factor = i == 2 ? wind : 1.0;
            out = {out.x + move[0] * factor, out.y + move[1] * factor, out.z + move[2] * factor};
        }
        return out;
    }

    MemberCheck CheckOf(const StructureMember& member) const {
        MemberCheck out;
        out.id = member.part->globalId;
        out.name = member.part->name;
        out.section = SectionName(member);
        out.material = member.part->materialName;
        out.lengthM = std::hypot(member.b.x - member.a.x, member.b.y - member.a.y, member.b.z - member.a.z);
        const auto strength = StrengthOf(out.material);
        const double e = StiffnessOf(out.material);
        for (const auto& factors : combinations_) {
            for (const auto& piece : member.pieces) {
                for (const bool isEnd : {false, true}) {
                    Six force{};
                    for (std::size_t i = 0; i < 3; ++i) {
                        const auto& ends = answers_[i].bars[piece.bar];
                        for (std::size_t k = 0; k < force.size(); ++k) {
                            force[k] += factors[i] * (isEnd ? -ends.to[k] : ends.from[k]);
                        }
                    }
                    const double push = force[0]; // What the start gives along the bar shortens it.
                    out.pushKn = std::max(out.pushKn, push / kKilo);
                    out.pullKn = std::max(out.pullKn, -push / kKilo);
                    out.shearKn = std::max(out.shearKn, std::hypot(force[1], force[2]) / kKilo);
                    out.momentKnm = std::max(out.momentKnm, std::abs(force[4]) / kKilo);
                    out.sideMomentKnm = std::max(out.sideMomentKnm, std::abs(force[5]) / kKilo);
                    if (strength) {
                        const double fy = *strength * 1e6;
                        const double chi = push > 0.0 ? BucklingShare(SpanLength(member, piece.span), member.values, e, fy) : 1.0;
                        const double use = std::abs(push) / (chi * member.values.area * fy) + std::abs(force[4]) / (member.values.wy * fy) + std::abs(force[5]) / (member.values.wz * fy);
                        out.use = std::max(out.use.value_or(0.0), use);
                    }
                }
            }
        }
        if (!strength && FactorsOf(out.material).densityKgM3 > 1500.0) { // Concrete
            constexpr double kSteel = 435.0e6;
            out.steelCm2 = out.momentKnm * kKilo / (0.9 * 0.9 * member.height * kSteel) * 1e4;
        }
        AddSag(member, out);
        return out;
    }

    [[nodiscard]] double SpanLength(const StructureMember& member, std::size_t span) const {
        const Vec3& a = model_.nodes[member.joints[span]].at;
        const Vec3& b = model_.nodes[member.joints[span + 1]].at;
        return std::hypot(b.x - a.x, b.y - a.y, b.z - a.z);
    }

    /// A short end beyond a column only turns with the beam, which says nothing about its span.
    [[nodiscard]] bool IsStub(const StructureMember& member, std::size_t span) const {
        double longest = 0.0;
        for (std::size_t i = 0; i + 1 < member.joints.size(); ++i) {
            longest = std::max(longest, SpanLength(member, i));
        }
        return SpanLength(member, span) < 0.1 * longest;
    }

    /// For beams, how far each span bends away from the line between its ends. For columns, how far they lean.
    void AddSag(const StructureMember& member, MemberCheck& out) const {
        double worst = 0.0;
        const auto keep = [&](double sag, double limit) {
            if (limit > 0.0 && sag / limit >= worst) {
                worst = sag / limit;
                out.sagMm = sag * kKilo;
                out.mostSagMm = limit * kKilo;
            }
        };
        for (const double wind : loads_.windKn > 0.0 ? std::vector{0.0, 1.0, -1.0} : std::vector{0.0}) {
            if (member.isColumn) {
                const Vec3 foot = MoveOf(member.joints.front(), wind);
                const Vec3 head = MoveOf(member.joints.back(), wind);
                keep(std::hypot(head.x - foot.x, head.y - foot.y), out.lengthM / 300.0);
                continue;
            }
            for (std::size_t span = 0; span + 1 < member.joints.size(); ++span) {
                const std::size_t from = member.joints[span];
                const std::size_t to = member.joints[span + 1];
                const double length = SpanLength(member, span);
                const double a = MoveOf(from, wind).z;
                const double b = MoveOf(to, wind).z;
                const auto isFree = [&](std::size_t node) { return model_.meeting[node].size() == 1 && !model_.nodes[node].isHeld[2]; };
                if (isFree(from) || isFree(to)) {
                    if (IsStub(member, span)) {
                        continue;
                    }
                    keep(std::abs(a - b), length / 150.0);
                    continue;
                }
                double most = 0.0;
                for (const auto& piece : member.pieces) {
                    if (piece.span != span) {
                        continue;
                    }
                    const std::size_t node = model_.bars[piece.bar].to;
                    const Vec3& p = model_.nodes[node].at;
                    const Vec3& start = model_.nodes[from].at;
                    const double share = std::hypot(p.x - start.x, p.y - start.y, p.z - start.z) / length;
                    most = std::max(most, std::abs(MoveOf(node, wind).z - a - (b - a) * share));
                }
                keep(most, length / 300.0);
            }
        }
    }

    void AddSupports() {
        for (std::size_t node = 0; node < model_.nodes.size(); ++node) {
            if (!model_.nodes[node].isHeld[2]) {
                continue;
            }
            SupportForce support;
            support.at = model_.nodes[node].at;
            support.part = model_.members[model_.meeting[node].front()].part->globalId;
            for (const auto& factors : combinations_) {
                Six sum{};
                for (std::size_t i = 0; i < 3; ++i) {
                    for (std::size_t k = 0; k < sum.size(); ++k) {
                        sum[k] += factors[i] * answers_[i].reactions[node][k];
                    }
                }
                support.downKn = std::max(support.downKn, sum[2] / kKilo);
                support.upKn = std::max(support.upKn, -sum[2] / kKilo);
                support.sideKn = std::max(support.sideKn, std::hypot(sum[0], sum[1]) / kKilo);
                support.momentKnm = std::max(support.momentKnm, std::hypot(sum[3], sum[4]) / kKilo);
            }
            out_.supports.push_back(support);
        }
    }

    const IfcDocument& building_;
    const StructureLoads& loads_;
    StructureModel model_;
    std::vector<FrameAnswer> answers_; // Weight, use, wind
    std::vector<Factors> combinations_;
    StructureCheck out_;
};

/// The number behind the letters, as in "S355" or "GL 24h"
std::optional<double> NumberBehind(const std::string& name, const std::string& letters) {
    for (std::size_t at = name.find(letters); at != std::string::npos; at = name.find(letters, at + 1)) {
        if (at > 0 && std::isalnum(static_cast<unsigned char>(name[at - 1]))) {
            continue;
        }
        std::size_t next = at + letters.size();
        next += next < name.size() && name[next] == ' ' ? 1 : 0;
        double value = 0.0;
        bool hasDigits = false;
        for (; next < name.size() && std::isdigit(static_cast<unsigned char>(name[next])) && value < 1e4; ++next) {
            value = value * 10.0 + (name[next] - '0');
            hasDigits = true;
        }
        if (hasDigits) {
            return value;
        }
    }
    return std::nullopt;
}

} // namespace

std::optional<double> StrengthOf(const std::string& material) {
    std::string name = material;
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    if (IsSteel(material)) {
        const auto* known = materials::Find(material);
        if (known && known->yieldStrength.value_or(0.0) > 0.0) {
            return known->yieldStrength;
        }
        const auto grade = NumberBehind(name, "S");
        if (grade && *grade >= 185.0 && *grade <= 960.0) {
            return grade;
        }
        return name.find("A992") != std::string::npos || name.find("A572") != std::string::npos ? 345.0 : name.find("A36") != std::string::npos ? 250.0 : 235.0;
    }
    const auto glued = NumberBehind(name, "GL");
    const auto sawn = NumberBehind(name, "C");
    const bool isWood = name.find("WOOD") != std::string::npos || name.find("TIMBER") != std::string::npos || name.find("GLULAM") != std::string::npos;
    if (glued && *glued >= 20.0 && *glued <= 40.0) {
        return *glued * 0.8 / 1.25;
    }
    if (isWood) {
        return (sawn && *sawn >= 14.0 && *sawn <= 50.0 ? *sawn : 24.0) * 0.8 / 1.3; // EN 1995 for loads that stay for months
    }
    return std::nullopt;
}

Result<StructureCheck> CheckStructure(const IfcDocument& building, const StructureLoads& loads) {
    return Checker(building, loads).Run();
}

} // namespace spark3d::bim
