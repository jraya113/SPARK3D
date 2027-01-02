#include "spark3d/document/model_checks.hpp"

#include "feature_support.hpp"
#include "spark3d/document/body_materials.hpp"
#include "spark3d/document/design_rules.hpp"
#include "spark3d/document/project_properties.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/related_items.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/kernel/surface_heal.hpp"
#include "spark3d/package/json_numbers.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <numbers>

namespace spark3d::document {

using namespace support;
using nlohmann::json;

namespace {

constexpr std::array<const char*, 11> kNames{"healthy", "closed", "material", "property", "holeSizes", "leastHole", "deepestHole", "innerRadius", "fitsInto", "mostMass", "formula"};
constexpr double kClose = 0.005; // mm

std::string Number(double value) {
    char text[40];
    std::snprintf(text, sizeof text, "%.4g", value);
    return text;
}

/// The numbers in a text, whatever stands between them. A comma counts as one between two numbers.
std::vector<double> NumbersIn(const std::string& text) {
    std::vector<double> out;
    for (std::size_t i = 0; i < text.size();) {
        const auto isDigit = [&](std::size_t at) { return at < text.size() && text[at] >= '0' && text[at] <= '9'; };
        if (!isDigit(i) && !(text[i] == '.' && isDigit(i + 1))) {
            ++i;
            continue;
        }
        double value = 0.0;
        for (; isDigit(i); ++i) {
            value = 10.0 * value + (text[i] - '0');
        }
        if (i < text.size() && text[i] == '.') {
            double place = 0.1;
            for (++i; isDigit(i); ++i, place *= 0.1) {
                value += place * (text[i] - '0');
            }
        }
        out.push_back(value);
    }
    return out;
}

/// The wall of a hole. One that is in several pieces is there once.
struct Hole {
    Vec3 at{};
    Vec3 way{};
    double radius = 0.0;
    double length = 0.0;
    double sweep = 0.0;
    std::vector<std::string> faces;
};

struct Body {
    BodySummary summary;
    Shape shape;
    std::vector<FaceRef> faces;
    std::vector<EdgeRef> edges;
    std::vector<Hole> holes;
};

std::vector<Hole> HolesOf(const Body& body) {
    std::vector<Hole> out;
    for (const auto& face : body.faces) {
        if (face.info.surfaceType != kernel::FaceSurfaceType::Cylinder || !kernel::IsHoleWall(body.shape, face.currentIndex)) {
            continue;
        }
        const auto wall = kernel::DescribeCylinderFace(body.shape, face.currentIndex);
        if (!wall || wall.value.radius <= 0.0 || wall.value.length <= 0.0) {
            continue;
        }
        const Vec3 way = wall.value.axis.direction;
        const Vec3 at = wall.value.axis.origin - way * Dot(wall.value.axis.origin, way);
        const double sweep = face.info.area / (wall.value.radius * wall.value.length);
        const auto same = std::find_if(out.begin(), out.end(), [&](const Hole& hole) {
            return std::abs(hole.radius - wall.value.radius) < kClose && Length(hole.at - at) < kClose && std::abs(Dot(hole.way, way)) > 1.0 - 1.0e-6;
        });
        if (same == out.end()) {
            out.push_back({at, way, wall.value.radius, wall.value.length, sweep, {face.id}});
        } else {
            same->sweep += sweep;
            same->length = std::max(same->length, wall.value.length);
            same->faces.push_back(face.id);
        }
    }
    return out;
}

bool IsWhole(const Hole& hole) { return hole.sweep > 1.5 * std::numbers::pi; }

/// Inner edges between two flat walls that end in a corner of three such edges. No mill makes them.
std::vector<std::string> SharpInnerEdges(const Body& body) {
    const auto bends = kernel::EdgeBends(body.shape);
    std::vector<const EdgeRef*> inner;
    for (const auto& edge : body.edges) {
        const auto index = static_cast<std::size_t>(edge.currentIndex);
        if (edge.currentIndex >= 0 && index < bends.size() && edge.info.curveType == kernel::EdgeCurveType::Line && bends[index] == kernel::EdgeBend::Inward) {
            inner.push_back(&edge);
        }
    }
    const auto isCorner = [&](const Vec3& at) {
        return std::count_if(inner.begin(), inner.end(), [&](const EdgeRef* e) { return Length(e->info.start - at) < kClose || Length(e->info.end - at) < kClose; }) >= 3;
    };
    std::vector<std::string> out;
    for (const auto* edge : inner) {
        // The edges of the floor have such a corner at both ends. The ones that go up from there are the trouble.
        if (isCorner(edge->info.start) != isCorner(edge->info.end)) {
            out.push_back(edge->id);
        }
    }
    return out;
}

} // namespace

std::vector<ModelCheck> UsualChecks() {
    return {{CheckKind::Healthy, 0.0, {}, {}},
            {CheckKind::Closed, 0.0, {}, {}},
            {CheckKind::HasMaterial, 0.0, {}, {}, true, false},
            {CheckKind::LeastHole, 1.0, {}, {}, true, false},
            {CheckKind::DeepestHole, 10.0, {}, {}, true, false},
            {CheckKind::InnerRadius, 1.0, {}, {}, true, false}};
}

std::string SerializeChecks(const std::vector<ModelCheck>& checks) {
    json list = json::array();
    for (const auto& check : checks) {
        list.push_back({{"kind", kNames.at(static_cast<std::size_t>(check.kind))}, {"value", check.value}, {"text", check.text}, {"message", check.message}, {"on", check.isOn}, {"error", check.isError}});
    }
    return json{{"format", "spark3d-checks"}, {"version", 1}, {"checks", list}}.dump(2, ' ', false, json::error_handler_t::replace);
}

kernel::Result<std::vector<ModelCheck>> ParseChecks(std::string_view text) {
    using Out = kernel::Result<std::vector<ModelCheck>>;
    try {
        const json j = json::parse(text);
        if (j.value("format", "") != "spark3d-checks") {
            return Out::Failure("This is no file with checks");
        }
        if (package::WholeNumber(j, "version", 0) > 1) {
            return Out::Failure("The checks come from a newer version of the program");
        }
        std::vector<ModelCheck> out;
        for (const auto& each : j.at("checks")) {
            const auto name = each.at("kind").get<std::string>();
            const auto kind = std::find(kNames.begin(), kNames.end(), name);
            if (kind == kNames.end()) {
                return Out::Failure("The program does not know the check '" + name + "'");
            }
            ModelCheck check;
            check.kind = static_cast<CheckKind>(kind - kNames.begin());
            check.value = each.value("value", 0.0);
            check.text = each.value("text", "");
            check.message = each.value("message", "");
            check.isOn = each.value("on", true);
            check.isError = each.value("error", true);
            if (!std::isfinite(check.value) || out.size() >= 200) {
                return Out::Failure("The checks are damaged");
            }
            out.push_back(std::move(check));
        }
        return Out::Success(std::move(out));
    } catch (const json::exception&) {
        return Out::Failure("The checks are damaged");
    }
}

namespace {

/// Runs the checks of a model
class ModelChecking {
public:
    ModelChecking(const ICommandSession& session, const std::vector<ModelCheck>& checks, const CheckSources& sources)
        : session_(session), checks_(checks), sources_(sources) {}

    std::vector<CheckFinding> Run();

private:
    void RunCheck(const ModelCheck& check);
    void Report(const std::string& usual, const std::string& body = {}, std::vector<std::string> faces = {},
                std::vector<std::string> edges = {}, const std::string& feature = {});
    void CheckHealth();
    void CheckInnerCorners();
    void CheckRoom();
    void CheckMass();

    const ICommandSession& session_;
    const std::vector<ModelCheck>& checks_;
    const CheckSources& sources_;
    std::vector<Body> bodies_;
    ParameterTable table_;
    std::vector<FeatureNode> features_;
    std::vector<CheckFinding> out_;
    std::size_t at_ = 0; // The check that runs
};

std::vector<CheckFinding> ModelChecking::Run() {
    for (const auto& summary : session_.ListBodies()) {
        if (auto shape = session_.GetBodyShape(summary.id)) {
            Body body{summary, std::move(shape.value), session_.ListFaces(summary.id), session_.ListEdges(summary.id), {}};
            if (!kernel::IsMesh(body.shape)) {
                body.holes = HolesOf(body);
            }
            bodies_.push_back(std::move(body));
        }
    }
    std::vector<ParameterInput> inputs;
    for (const auto& p : session_.ListGlobalParameters()) {
        inputs.push_back({p.name, p.expression});
    }
    static_cast<void>(table_.SetExpressions(inputs));
    features_ = session_.ListFeatures();
    for (at_ = 0; at_ < checks_.size(); ++at_) {
        RunCheck(checks_[at_]);
    }
    return out_;
}

void ModelChecking::RunCheck(const ModelCheck& check) {
    if (!check.isOn) {
        return;
    }
    const auto eachHole = [&](const auto& isWrong, const auto& textOf) {
        for (const auto& body : bodies_) {
            for (const auto& hole : body.holes) {
                if (IsWhole(hole) && isWrong(hole)) {
                    Report(textOf(hole), body.summary.id, hole.faces);
                }
            }
        }
    };
    switch (check.kind) {
    case CheckKind::Healthy:
        CheckHealth();
        break;
    case CheckKind::Closed:
        for (const auto& body : bodies_) {
            if (kernel::IsMesh(body.shape)) {
                Report("The body is a mesh, not a solid", body.summary.id);
            } else if (body.summary.volume <= 0.0) {
                Report("The body is a surface, not a solid", body.summary.id);
            }
        }
        break;
    case CheckKind::HasMaterial:
        for (const auto& body : bodies_) {
            if (sources_.materialOf && sources_.materialOf(body.summary.id).empty()) {
                Report("Nobody chose a material for this body", body.summary.id);
            }
        }
        break;
    case CheckKind::HasProperty:
        if (TextOf(PropertiesOf(session_), check.text).empty()) {
            Report("The property '" + check.text + "' is empty");
        }
        break;
    case CheckKind::HoleSizes: {
        const auto sizes = NumbersIn(check.text);
        eachHole(
            [&](const Hole& hole) {
                return std::none_of(sizes.begin(), sizes.end(),
                                    [&](double size) { return std::abs(size - 2.0 * hole.radius) < kClose; });
            },
            [](const Hole& hole) {
                return "A hole of " + Number(2.0 * hole.radius) + " mm is not in the list of allowed sizes";
            });
        break;
    }
    case CheckKind::LeastHole:
        eachHole([&](const Hole& hole) { return 2.0 * hole.radius < check.value - kClose; },
                 [&](const Hole& hole) { return "A hole of " + Number(2.0 * hole.radius) + " mm is smaller than " + Number(check.value) + " mm"; });
        break;
    case CheckKind::DeepestHole:
        eachHole([&](const Hole& hole) { return hole.length > 2.0 * hole.radius * check.value + kClose; },
                 [&](const Hole& hole) {
                     return "A hole is " + Number(hole.length / (2.0 * hole.radius)) + " times as deep as wide, and " +
                            Number(check.value) + " times is the most";
                 });
        break;
    case CheckKind::InnerRadius:
        CheckInnerCorners();
        break;
    case CheckKind::FitsInto: {
        CheckRoom();
        break;
    }
    case CheckKind::MostMass: CheckMass(); break;
    case CheckKind::Formula: {
        // The language of the rules knows comparisons, which the formulas of sizes don't have.
        const auto run = RunRule({"Check", "if (" + check.text + ") note('yes'); else note('no');"}, table_, features_);
        if (!run) {
            Report("The check '" + check.text + "' can't be worked out: " + run.error);
        } else if (run.value.notes != std::vector<std::string>{"yes"}) {
            Report("This is not true: " + check.text);
        }
        break;
    }
    }
}

void ModelChecking::Report(const std::string& usual, const std::string& body, std::vector<std::string> faces,
                           std::vector<std::string> edges, const std::string& feature) {
    out_.push_back({at_, checks_[at_].message.empty() ? usual : checks_[at_].message, body, feature, std::move(faces), std::move(edges)});
}

void ModelChecking::CheckHealth() {
    for (const auto& f : features_) {
        if (!f.error.empty() && !f.suppressed && !f.rolledBack) {
            Report(f.name + ": " + f.error, {}, {}, {}, f.id);
        }
    }
    for (const auto& body : bodies_) {
        if (const auto valid = session_.ValidateBody(body.summary.id); !valid.isValid) {
            Report("The body is damaged: " + valid.message, body.summary.id);
        }
        const auto faults = kernel::FindFaults({body.shape}, 0.0);
        const auto has = [&](kernel::FaultKind kind) {
            return std::any_of(faults.value.begin(), faults.value.end(), [kind](const auto& fault) { return fault.kind == kind; });
        };
        if (has(kernel::FaultKind::LineTouch)) {
            Report("Parts of the body touch only along a line, and such a part cannot be made", body.summary.id);
        }
        if (has(kernel::FaultKind::EmptyWall)) {
            Report("A wall of the body has no thickness, because a round face just reaches another face", body.summary.id);
        }
    }
}

void ModelChecking::CheckInnerCorners() {
    const auto& check = checks_[at_];
    for (const auto& body : bodies_) {
        if (kernel::IsMesh(body.shape)) {
            continue;
        }
        if (auto edges = SharpInnerEdges(body); !edges.empty()) {
            Report("A mill can't make " + std::to_string(edges.size()) + " sharp inner corner" + (edges.size() == 1 ? "" : "s") +
                       ". Round them with at least " + Number(check.value) + " mm",
                   body.summary.id, {}, std::move(edges));
        }
        for (const auto& hole : body.holes) {
            if (!IsWhole(hole) && hole.sweep < 0.9 * std::numbers::pi && hole.radius < check.value - kClose) {
                Report("An inner corner has a radius of " + Number(hole.radius) + " mm, and " + Number(check.value) +
                           " mm is the least",
                       body.summary.id, hole.faces);
            }
        }
    }
}

void ModelChecking::CheckRoom() {
    const auto& check = checks_[at_];
    auto room = NumbersIn(check.text);
    if (room.size() != 3) {
        Report("Write the largest size as 400 x 300 x 200");
        return;
    }
    std::sort(room.begin(), room.end());
    for (const auto& body : bodies_) {
        std::array size{body.summary.bounds.SizeX(), body.summary.bounds.SizeY(), body.summary.bounds.SizeZ()};
        std::sort(size.begin(), size.end());
        if (size[0] > room[0] + kClose || size[1] > room[1] + kClose || size[2] > room[2] + kClose) {
            Report("The body is " + Number(size[2]) + " x " + Number(size[1]) + " x " + Number(size[0]) +
                       " mm, which is larger than " + check.text,
                   body.summary.id);
        }
    }
}

void ModelChecking::CheckMass() {
    const auto& check = checks_[at_];
    std::vector<std::string> ids;
    for (const auto& body : bodies_) {
        ids.push_back(body.summary.id);
    }
    const auto mass =
        ids.empty() ? kernel::Result<MassReport>::Failure("")
                    : MassOf(session_, ids, sources_.densityOf ? sources_.densityOf : [](const std::string&) { return 1000.0; });
    if (mass && mass.value.kg > check.value * (1.0 + 1.0e-9)) {
        Report("The model weighs " + Number(mass.value.kg) + " kg, and " + Number(check.value) + " kg is the most");
    }
}

} // namespace

std::vector<CheckFinding> RunChecks(const ICommandSession& session, const std::vector<ModelCheck>& checks, const CheckSources& sources) {
    return ModelChecking(session, checks, sources).Run();
}

} // namespace spark3d::document
