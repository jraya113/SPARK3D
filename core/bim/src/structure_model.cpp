#include "structure_model.hpp"

#include "spark3d/bim/part_form.hpp"
#include "spark3d/materials/material_library.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <numeric>
#include <optional>
#include <utility>

namespace spark3d::bim {

namespace {

Vec3 Minus(const Vec3& a, const Vec3& b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}
double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
double Length(const Vec3& a) {
    return std::sqrt(Dot(a, a));
}
Vec3 On(const Vec3& a, const Vec3& b, double t) {
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
}

std::vector<std::vector<Vec3>> Around(const std::vector<std::vector<Vec3>>& edges, const Vec3& middle) {
    auto out = edges;
    for (auto& loop : out) {
        for (auto& p : loop) {
            p = {p.x - middle.x, p.y - middle.y, 0.0};
        }
    }
    return out;
}

std::optional<StructureMember> ColumnOf(const IfcElement& part) {
    const auto form = FormOf(part);
    if (!form || form->outline.empty()) {
        return std::nullopt;
    }
    StructureMember out;
    out.part = &part;
    out.isColumn = true;
    const Vec3 box = part.bounds.Center();
    out.values = ValuesOf(Around(form->outline, box)); // Close to 0, so that nothing is lost far from the origin
    const Vec3 middle{box.x + out.values.centerY, box.y + out.values.centerZ, 0.0};
    out.a = {middle.x, middle.y, part.bounds.min.z};
    out.b = {middle.x, middle.y, part.bounds.max.z};
    out.side = {1.0, 0.0, 0.0};
    out.up = {0.0, 1.0, 0.0};
    out.width = part.bounds.SizeX();
    out.height = part.bounds.SizeY();
    return out;
}

std::optional<StructureMember> BeamOf(const IfcElement& part) {
    const auto form = FormOf(part);
    if (!form || form->line.size() != 2) {
        return std::nullopt;
    }
    StructureMember out;
    out.part = &part;
    out.a = form->line[0];
    out.b = form->line[1];
    const bool isPlain = form->section.IsEmpty();
    const SectionFrame frame = FrameOf(*form);
    out.side = frame.side;
    out.up = frame.up;
    const auto size = isPlain ? std::array{form->width, form->height} : SizeOf(form->section);
    out.width = size[0];
    out.height = size[1];
    out.values = isPlain ? RectangleValues(form->width, form->height) : ValuesOf(form->section.edges);
    return out;
}

/// How far the section reaches in a direction
double Reach(const StructureMember& member, const Vec3& way) {
    return (std::abs(Dot(member.side, way)) * member.width + std::abs(Dot(member.up, way)) * member.height) * 0.5;
}

/// Where two lines are closest, from 0 at the start of each to 1 at its end
std::pair<double, double> Closest(const StructureMember& p, const StructureMember& q) {
    const Vec3 u = Minus(p.b, p.a);
    const Vec3 v = Minus(q.b, q.a);
    const Vec3 w = Minus(p.a, q.a);
    const double a = Dot(u, u);
    const double b = Dot(u, v);
    const double c = Dot(v, v);
    const double d = Dot(u, w);
    const double e = Dot(v, w);
    const double apart = a * c - b * b;
    const auto onP = [&](double t) { return std::clamp((b * t - d) / a, 0.0, 1.0); };
    const auto onQ = [&](double s) { return std::clamp((b * s + e) / c, 0.0, 1.0); };
    if (apart > 1e-4 * a * c) {
        const double s = std::clamp((b * e - c * d) / apart, 0.0, 1.0);
        const double t = onQ(s);
        return {onP(t), t};
    }
    // Along each other: only their ends can meet.
    std::pair<double, double> best{0.0, 0.0};
    double least = 1e300;
    for (const double s : {0.0, 1.0}) {
        for (const double t : {0.0, 1.0}) {
            if (const double far = Length(Minus(On(p.a, p.b, s), On(q.a, q.b, t))); far < least) {
                least = far;
                best = {s, t};
            }
        }
    }
    return best;
}

/// A place on a member that becomes a node
struct Mark {
    std::size_t member = 0;
    double at = 0.0; // Meters from its start
    std::size_t group = 0;
};

class Maker {
public:
    Maker(const IfcDocument& building, const StructureLoads& loads) : building_(building), loads_(loads) {}

    StructureModel Run() {
        for (const auto& part : building_.Elements()) {
            const bool isColumn = part.type == IfcElementType::Column;
            if ((!isColumn && part.type != IfcElementType::Beam) || part.bounds.Volume() <= 0.0) {
                continue;
            }
            auto member = isColumn ? ColumnOf(part) : BeamOf(part);
            if (member && member->values.area > 0.0 && Length(Minus(member->b, member->a)) > 0.02) {
                model_.members.push_back(std::move(*member));
            } else {
                model_.notes.push_back("\"" + part.name + "\" has a shape without a clear line, so it is not in the calculation.");
            }
        }
        FindJoints();
        MakeNodes();
        MakeBars();
        Support();
        return std::move(model_);
    }

private:
    [[nodiscard]] double LengthOf(std::size_t member) const { return Length(Minus(model_.members[member].b, model_.members[member].a)); }

    void FindJoints() {
        constexpr double kGap = 0.03;
        const auto& all = model_.members;
        std::vector<std::size_t> order(all.size());
        std::iota(order.begin(), order.end(), 0U);
        const auto& low = [&](std::size_t i) { return std::min(all[i].a.x, all[i].b.x) - std::max(all[i].width, all[i].height); };
        const auto& high = [&](std::size_t i) { return std::max(all[i].a.x, all[i].b.x) + std::max(all[i].width, all[i].height); };
        std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return low(a) < low(b); });
        for (std::size_t i = 0; i < order.size(); ++i) {
            for (std::size_t j = i + 1; j < order.size() && low(order[j]) <= high(order[i]) + kGap; ++j) {
                const auto& p = all[order[i]];
                const auto& q = all[order[j]];
                const auto [s, t] = Closest(p, q);
                const Vec3 gap = Minus(On(p.a, p.b, s), On(q.a, q.b, t));
                const double far = Length(gap);
                const Vec3 way = far > 1e-9 ? Vec3{gap.x / far, gap.y / far, gap.z / far} : Vec3{};
                if (far <= Reach(p, way) + Reach(q, way) + kGap) {
                    const std::size_t group = groups_.size();
                    groups_.push_back(group);
                    Put(order[i], s, group);
                    Put(order[j], t, group);
                }
            }
        }
    }

    std::size_t Root(std::size_t group) {
        while (groups_[group] != group) {
            group = groups_[group] = groups_[groups_[group]];
        }
        return group;
    }

    /// Places on a member that are closer than 20 mm are one.
    void Put(std::size_t member, double share, std::size_t group) {
        const double at = share * LengthOf(member);
        for (const auto& mark : marks_) {
            if (mark.member == member && std::abs(mark.at - at) < 0.02) {
                groups_[Root(group)] = Root(mark.group);
            }
        }
        marks_.push_back({member, at, group});
    }

    void MakeNodes() {
        for (std::size_t i = 0; i < model_.members.size(); ++i) { // Free ends are nodes too.
            for (const double share : {0.0, 1.0}) {
                groups_.push_back(groups_.size());
                Put(i, share, groups_.size() - 1);
            }
        }
        struct Sum {
            Vec3 at{};
            double count = 0.0;
        };
        std::vector<std::array<Sum, 3>> places(groups_.size()); // On columns, within beams, at the ends of beams
        for (const auto& mark : marks_) {
            const auto& member = model_.members[mark.member];
            const double length = LengthOf(mark.member);
            const bool isEnd = mark.at < 0.02 || mark.at > length - 0.02;
            auto& sum = places[Root(mark.group)][member.isColumn ? 0 : isEnd ? 2 : 1];
            const Vec3 p = On(member.a, member.b, mark.at / length);
            sum.at = {sum.at.x + p.x, sum.at.y + p.y, sum.at.z + p.z};
            sum.count += 1.0;
        }
        nodeOf_.assign(groups_.size(), 0);
        for (std::size_t i = 0; i < groups_.size(); ++i) {
            if (Root(i) != i) {
                continue;
            }
            const auto middle = [](const Sum& sum) { return Vec3{sum.at.x / sum.count, sum.at.y / sum.count, sum.at.z / sum.count}; };
            const auto& [onColumn, within, ends] = places[i];
            Vec3 at = middle(onColumn.count > 0.0 ? onColumn : within.count > 0.0 ? within : ends);
            if (onColumn.count > 0.0 && within.count + ends.count > 0.0) {
                at.z = middle(within.count > 0.0 ? within : ends).z;
            }
            nodeOf_[i] = model_.nodes.size();
            model_.nodes.push_back({at, {}});
        }
    }

    void MakeBars() {
        std::vector<std::vector<Mark>> own(model_.members.size());
        for (const auto& mark : marks_) {
            own[mark.member].push_back(mark);
        }
        model_.meeting.resize(model_.nodes.size());
        for (std::size_t i = 0; i < model_.members.size(); ++i) {
            auto& member = model_.members[i];
            std::sort(own[i].begin(), own[i].end(), [](const Mark& a, const Mark& b) { return a.at < b.at; });
            for (const auto& mark : own[i]) {
                const std::size_t node = nodeOf_[Root(mark.group)];
                if (std::find(member.joints.begin(), member.joints.end(), node) == member.joints.end()) {
                    member.joints.push_back(node);
                    model_.meeting[node].push_back(i);
                }
            }
            for (std::size_t span = 0; span + 1 < member.joints.size(); ++span) {
                Divide(i, span);
            }
        }
        for (std::size_t i = 0; loads_.beamsAreHinged && i < model_.members.size(); ++i) {
            const auto& member = model_.members[i];
            if (member.isColumn || member.pieces.empty()) {
                continue;
            }
            // A free end stays rigid, and one that meets only the end of another beam goes on into it.
            model_.bars[member.pieces.front().bar].isHingedFrom = model_.meeting[member.joints.front()].size() > 1;
            model_.bars[member.pieces.back().bar].isHingedTo = model_.meeting[member.joints.back()].size() > 1;
        }
    }

    void Divide(std::size_t index, std::size_t span) {
        auto& member = model_.members[index];
        const std::size_t from = member.joints[span];
        const std::size_t to = member.joints[span + 1];
        const Vec3 a = model_.nodes[from].at;
        const Vec3 b = model_.nodes[to].at;
        const double length = Length(Minus(b, a));
        if (length < 1e-3) {
            return;
        }
        const int pieces = 2 * std::clamp(static_cast<int>(std::ceil(length / 1.0)), 1, 6);
        const double e = StiffnessOf(member.part->materialName);
        std::size_t last = from;
        for (int i = 1; i <= pieces; ++i) {
            std::size_t next = to;
            if (i < pieces) {
                next = model_.nodes.size();
                model_.nodes.push_back({On(a, b, static_cast<double>(i) / pieces), {}});
                model_.meeting.push_back({index});
            }
            member.pieces.push_back({model_.bars.size(), span});
            model_.bars.push_back({last, next, e, e / (IsSteel(member.part->materialName) ? 2.6 : 2.4), member.values, member.side});
            model_.memberOf.push_back(index);
            last = next;
        }
    }

    /// Columns that nothing carries stand on the ground, and ends of beams can lie on walls.
    void Support() {
        const std::array<bool, 6> fixed{true, true, true, true, true, true};
        const std::array<bool, 6> hinged{true, true, true, false, false, true}; // It can't spin around itself.
        const std::array<bool, 6> laid{true, true, true, false, false, false};
        for (const auto& member : model_.members) {
            if (member.joints.empty()) {
                continue;
            }
            if (member.isColumn) {
                if (model_.meeting[member.joints.front()].size() == 1) {
                    model_.nodes[member.joints.front()].isHeld = loads_.feetAreFixed ? fixed : hinged;
                }
                continue;
            }
            for (const std::size_t node : {member.joints.front(), member.joints.back()}) {
                if (model_.meeting[node].size() == 1 && LiesOnWall(member, model_.nodes[node].at)) {
                    model_.nodes[node].isHeld = laid;
                    model_.nodes[node].isHeld[3] = std::abs(member.b.x - member.a.x) >= std::abs(member.b.y - member.a.y); // It can't roll over.
                    model_.nodes[node].isHeld[4] = !model_.nodes[node].isHeld[3];
                }
            }
        }
    }

    [[nodiscard]] bool LiesOnWall(const StructureMember& beam, const Vec3& end) const {
        constexpr double kNear = 0.03;
        return std::any_of(building_.Elements().begin(), building_.Elements().end(), [&](const IfcElement& wall) {
            const auto& box = wall.bounds;
            return wall.type == IfcElementType::Wall && end.x > box.min.x - kNear && end.x < box.max.x + kNear && end.y > box.min.y - kNear &&
                   end.y < box.max.y + kNear && end.z > box.min.z && end.z - beam.height * 0.5 < box.max.z + kNear;
        });
    }

    const IfcDocument& building_;
    const StructureLoads& loads_;
    StructureModel model_;
    std::vector<Mark> marks_;
    std::vector<std::size_t> groups_; // Marks that meet have the same root.
    std::vector<std::size_t> nodeOf_; // Of each root
};

std::string Lower(const std::string& text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

} // namespace

StructureModel ModelOf(const IfcDocument& building, const StructureLoads& loads) {
    return Maker(building, loads).Run();
}

bool IsSteel(const std::string& material) {
    return Lower(material).find("steel") != std::string::npos;
}

double StiffnessOf(const std::string& material) {
    if (const auto* known = materials::Find(material); known && known->youngsModulus.value_or(0.0) > 0.0) {
        return *known->youngsModulus * 1e6;
    }
    if (IsSteel(material)) {
        return 210.0e9;
    }
    const std::string name = Lower(material);
    const bool isWood = name.find("wood") != std::string::npos || name.find("timber") != std::string::npos || name.find("glulam") != std::string::npos;
    return isWood ? 11.0e9 : 31.0e9; // Concrete C25/30
}

} // namespace spark3d::bim
