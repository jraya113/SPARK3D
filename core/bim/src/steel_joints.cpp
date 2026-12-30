#include "detail_parts.hpp"

#include "special_shapes.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/plain_text.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>

namespace spark3d::bim {

namespace {

constexpr double kMm = 1000.0; // In a meter

struct Bolt {
    int size = 0;
    double area = 0.0; // mm2 of its thread
};
constexpr std::array kBolts{Bolt{12, 84.3}, Bolt{16, 157.0}, Bolt{20, 245.0}, Bolt{24, 353.0}, Bolt{30, 561.0}};

const char* KeyOf(JointPlace place) {
    return place == JointPlace::Start ? kJointStart : place == JointPlace::End ? kJointEnd : kJointFoot;
}

Vec3 Along(const Vec3& a, const Vec3& way, double by) {
    return {a.x + way.x * by, a.y + way.y * by, a.z + way.z * by};
}

/// The end of the part, with a direction that leads out of it
struct EndFrame {
    Vec3 at{};
    Vec3 out{};
    Vec3 side{};
    Vec3 up{};
    double width = 0.0;
    double height = 0.0;
};

std::optional<EndFrame> EndOfPart(const IfcElement& part, JointPlace place) {
    const auto run = StraightOf(part, true);
    if (!run) {
        return std::nullopt;
    }
    const auto& f = run->frame;
    const bool isEnd = place == JointPlace::End;
    const Vec3 out = isEnd ? f.along : Vec3{-f.along.x, -f.along.y, -f.along.z};
    return EndFrame{Along(f.start, f.along, isEnd ? f.length : 0.0), out, f.side, f.up, run->width, run->height};
}

struct PlateSize {
    double width = 0.0;
    double height = 0.0;
    std::vector<std::array<double, 2>> bolts; // From the middle of the plate
};

/// Feet have their bolts beside the column. The plate of a beam has them between its flanges.
PlateSize PlateOf(const EndFrame& end, JointPlace place, const SteelJoint& joint) {
    const double d = joint.bolt / kMm;
    PlateSize out;
    double halfX = 0.0;
    double halfY = 0.0;
    if (place == JointPlace::Foot) {
        halfX = end.width * 0.5 + 2.0 * d;
        halfY = end.height * 0.5 + 2.0 * d;
        out.width = 2.0 * (halfX + 2.0 * d);
        out.height = 2.0 * (halfY + 2.0 * d);
    } else {
        out.width = std::max(end.width, 0.06 + 5.0 * d);
        out.height = end.height + 0.02;
        halfX = out.width * 0.5 - 1.5 * d;
        halfY = end.height * 0.5 - 0.015 - 1.5 * d;
    }
    const auto spread = [](double half, int count, int i) { return count == 1 ? 0.0 : -half + 2.0 * half * i / (count - 1); };
    for (int row = 0; row < joint.rows; ++row) {
        for (int column = 0; column < joint.columns; ++column) {
            const bool isInner = row > 0 && row + 1 < joint.rows && column > 0 && column + 1 < joint.columns;
            if (place != JointPlace::Foot || !isInner) { // The column stands in the middle.
                out.bolts.push_back({spread(halfX, joint.columns, column), spread(halfY, joint.rows, row)});
            }
        }
    }
    return out;
}

std::string ProblemOf(const EndFrame& end, JointPlace place, const SteelJoint& joint) {
    const bool isKnown = std::any_of(kBolts.begin(), kBolts.end(), [&](const Bolt& each) { return each.size == joint.bolt; });
    if (!isKnown || !(joint.plate >= 4.0 && joint.plate <= 200.0) || joint.rows < 1 || joint.columns < 2 || joint.rows > 12 || joint.columns > 12 || (place == JointPlace::Foot && joint.rows < 2)) {
        return "The joint needs a plate of 4 to 200 mm and at least two bolts.";
    }
    const auto plate = PlateOf(end, place, joint);
    for (std::size_t i = 0; i < plate.bolts.size(); ++i) {
        for (std::size_t j = i + 1; j < plate.bolts.size(); ++j) {
            if (std::hypot(plate.bolts[i][0] - plate.bolts[j][0], plate.bolts[i][1] - plate.bolts[j][1]) < 2.2 * joint.bolt / kMm) {
                return "The bolts are too close to each other. Take fewer or smaller ones.";
            }
        }
    }
    return {};
}

/// How far it is from a point to the shape in a direction, or nothing
std::optional<double> WayTo(const ElementMesh& mesh, const Vec3& from, const Vec3& way) {
    double best = std::numeric_limits<double>::infinity();
    for (const auto& t : mesh.triangles) {
        const Vec3& a = mesh.points[t[0]];
        const Vec3 u{mesh.points[t[1]].x - a.x, mesh.points[t[1]].y - a.y, mesh.points[t[1]].z - a.z};
        const Vec3 v{mesh.points[t[2]].x - a.x, mesh.points[t[2]].y - a.y, mesh.points[t[2]].z - a.z};
        const Vec3 p{way.y * v.z - way.z * v.y, way.z * v.x - way.x * v.z, way.x * v.y - way.y * v.x};
        const double turn = u.x * p.x + u.y * p.y + u.z * p.z;
        if (std::abs(turn) < 1e-12) {
            continue;
        }
        const Vec3 s{from.x - a.x, from.y - a.y, from.z - a.z};
        const double g = (s.x * p.x + s.y * p.y + s.z * p.z) / turn;
        const Vec3 q{s.y * u.z - s.z * u.y, s.z * u.x - s.x * u.z, s.x * u.y - s.y * u.x};
        const double h = (way.x * q.x + way.y * q.y + way.z * q.z) / turn;
        const double far = (v.x * q.x + v.y * q.y + v.z * q.z) / turn;
        if (g >= -1e-9 && h >= -1e-9 && g + h <= 1.0 + 1e-9 && far > 0.0) {
            best = std::min(best, far);
        }
    }
    return std::isfinite(best) ? std::optional(best) : std::nullopt;
}

/// From the middle of the beam to the nearest side of what it runs into, no further than half a meter past its end
std::optional<double> FaceBefore(const IfcDocument& building, const IfcElement& beam, const Vec3& middle, const Vec3& way, double half) {
    std::optional<double> best;
    for (const auto& other : building.Elements()) {
        const bool isSolid = other.type == IfcElementType::Column || other.type == IfcElementType::Beam || other.type == IfcElementType::Wall;
        if (!isSolid || other.globalId == beam.globalId) {
            continue;
        }
        const auto& box = other.bounds;
        const Vec3 end = Along(middle, way, half);
        if (box.min.x > end.x + 0.5 || box.max.x < end.x - 0.5 || box.min.y > end.y + 0.5 || box.max.y < end.y - 0.5 || box.min.z > end.z + 0.5 || box.max.z < end.z - 0.5) {
            continue;
        }
        const auto far = WayTo(ShapeOf(other), middle, way);
        if (far && *far > half - 0.6 && *far < half + 0.5 && (!best || *far < *best)) {
            best = far;
        }
    }
    return best;
}

/// Makes the beam end where its plate begins.
Result<bool> CutToFace(IfcDocument& building, const IfcElement& beam, JointPlace place, double plate) {
    using Answer = Result<bool>;
    auto form = *FormOf(beam);
    const auto end = *EndOfPart(beam, place);
    const Vec3 middle{(form.line[0].x + form.line[1].x) * 0.5, (form.line[0].y + form.line[1].y) * 0.5, (form.line[0].z + form.line[1].z) * 0.5};
    const double half = std::hypot(form.line[1].x - form.line[0].x, form.line[1].y - form.line[0].y, form.line[1].z - form.line[0].z) * 0.5;
    const auto face = FaceBefore(building, beam, middle, end.out, half);
    if (!face) {
        return Answer::Failure(beam.name + " does not run into a column, a beam or a wall at this end.");
    }
    form.line[place == JointPlace::Start ? 0 : 1] = Along(middle, end.out, *face - plate);
    return ChangeForm(building, beam.globalId, std::move(form));
}

} // namespace

const std::vector<int>& BoltSizes() {
    static const auto kSizes = []() {
        std::vector<int> sizes;
        for (const auto& each : kBolts) {
            sizes.push_back(each.size);
        }
        return sizes;
    }();
    return kSizes;
}

bool TakesJoint(const IfcElement& part, JointPlace place) {
    return part.type == (place == JointPlace::Foot ? IfcElementType::Column : IfcElementType::Beam) && StraightOf(part, true);
}

std::optional<SteelJoint> JointOf(const IfcElement& part, JointPlace place) {
    const auto found = part.properties.find(KeyOf(place));
    const auto end = found == part.properties.end() || !TakesJoint(part, place) ? std::nullopt : EndOfPart(part, place);
    if (!end) {
        return std::nullopt;
    }
    auto values = ValuesFrom(found->second);
    const auto whole = [&](const char* key) { return static_cast<int>(std::clamp(values[key], 0.0, 1000.0)); };
    const SteelJoint joint{values["plate"], whole("bolt"), whole("rows"), whole("columns")};
    return ProblemOf(*end, place, joint).empty() ? std::optional(joint) : std::nullopt;
}

std::vector<IfcElement> JointParts(const IfcElement& part, JointPlace place, const SteelJoint& joint) {
    const auto found = EndOfPart(part, place);
    if (!found) {
        return {};
    }
    const EndFrame& end = *found;
    const auto size = PlateOf(end, place, joint);
    const double thick = joint.plate / kMm;
    std::vector<std::array<double, 2>> corners{{-size.width / 2, -size.height / 2}, {size.width / 2, -size.height / 2}, {size.width / 2, size.height / 2}, {-size.width / 2, size.height / 2}};
    const auto at = [&](double u, double v, double out) { return Along(Along(Along(end.at, end.side, u), end.up, v), end.out, out); };
    ElementMesh plate;
    AddPushed(plate, corners, {{0, 1, 2}, {0, 2, 3}}, {end.out.x * thick, end.out.y * thick, end.out.z * thick}, [&](double u, double v) { return at(u, v, 0.0); });
    std::vector<IfcElement> out;
    out.push_back(DetailOf(part, IfcElementType::Generic, KeyOf(place), "Plate " + NumberText(joint.plate) + " mm", part.materialName));
    out.back().ifcClass = "IFCPLATE";
    SetShape(out.back(), std::move(plate));

    // A foot is held in the concrete below. Other bolts go through the plate and what it lies on.
    const double d = joint.bolt / kMm;
    const double deep = place == JointPlace::Foot ? 15.0 * d : thick + 1.5 * d;
    ElementMesh bolts;
    const auto add = [&](const ElementMesh& rod) {
        const auto first = static_cast<std::uint32_t>(bolts.points.size());
        bolts.points.insert(bolts.points.end(), rod.points.begin(), rod.points.end());
        for (const auto& t : rod.triangles) {
            bolts.triangles.push_back({t[0] + first, t[1] + first, t[2] + first});
        }
    };
    for (const auto& bolt : size.bolts) {
        add(RodShape({at(bolt[0], bolt[1], -0.65 * d), at(bolt[0], bolt[1], 0.0)}, 0.8 * d, 0.0, 6)); // Its head
        add(RodShape({at(bolt[0], bolt[1], 0.0), at(bolt[0], bolt[1], thick + deep)}, 0.5 * d, 0.0, 8));
    }
    out.push_back(DetailOf(part, IfcElementType::Generic, KeyOf(place), std::to_string(size.bolts.size()) + " bolts M" + std::to_string(joint.bolt), "Steel 8.8"));
    out.back().ifcClass = "IFCMECHANICALFASTENER";
    SetShape(out.back(), std::move(bolts));
    return out;
}

Result<bool> SetJoint(IfcDocument& building, const std::string& id, JointPlace place, const std::optional<SteelJoint>& wanted) {
    using Answer = Result<bool>;
    IfcDocument trial = building;
    auto part = trial.FindElement(id);
    if (!part || !TakesJoint(*part, place)) {
        return Answer::Failure("Only beams, and columns at their feet, can have such a joint.");
    }
    const auto old = JointOf(*part, place);
    part->properties.erase(KeyOf(place));
    if (wanted) {
        if (const std::string problem = ProblemOf(*EndOfPart(*part, place), place, *wanted); !problem.empty()) {
            return Answer::Failure(problem);
        }
        part->properties[KeyOf(place)] = "plate=" + NumberText(wanted->plate) + " bolt=" + std::to_string(wanted->bolt) + " rows=" + std::to_string(wanted->rows) +
                                         " columns=" + std::to_string(wanted->columns);
    }
    trial.UpdateElement(*part);
    if (place == JointPlace::Foot) { // The column stands on its plate.
        auto form = *FormOf(*part);
        const double lift = ((wanted ? wanted->plate : 0.0) - (old ? old->plate : 0.0)) / kMm;
        for (auto& loop : form.outline) {
            for (auto& p : loop) {
                p.z += lift;
            }
        }
        form.height -= lift;
        if (const auto done = ChangeForm(trial, id, std::move(form)); !done) {
            return done;
        }
    } else if (wanted) {
        if (const auto done = CutToFace(trial, *part, place, wanted->plate / kMm); !done) {
            return done;
        }
    }
    UpdateDetails(trial);
    building = std::move(trial);
    return Answer::Success(true);
}

BoltStrength StrengthOf(const SteelJoint& joint) {
    const auto found = std::find_if(kBolts.begin(), kBolts.end(), [&](const Bolt& each) { return each.size == joint.bolt; });
    if (found == kBolts.end()) {
        return {};
    }
    constexpr double kUltimate = 800.0; // MPa for class 8.8
    const double one = kUltimate * found->area / 1.25 / 1000.0;
    const double count = joint.rows * joint.columns;
    return {0.6 * one * count, 0.9 * one * count};
}

} // namespace spark3d::bim
