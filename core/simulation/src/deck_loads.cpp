// The loads, spread over the nodes.
#include "deck_writer.hpp"

#include "bolt_cut.hpp"
#include "integrate.hpp"
#include "vec.hpp"

#include <algorithm>
#include <functional>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::simulation {

namespace {

constexpr double kMmPerM = 1000.0;
constexpr double kMilliwatt = 1000.0;  // From W

Vec3 DirectionOf(const Load& load, const FaceFrame& frame) {
    return Unit(load.along == LoadDirection::Vector ? load.direction : frame.axis);
}

} // namespace

std::optional<std::string> DeckWriter::AddHeatSpot(const Load& load, const std::vector<int>& faces) {
    double area = 0.0;
    const double radius = 0.5 * load.diameter;
    ForEachPointNear(mesh_, faces, load.at, radius, [&](const SurfacePoint& p) { area += p.area; });
    if (!(area > 0.0)) {
        return "\"" + load.name + "\" is not on its face. Edit it and change its place";
    }
    ForEachPointNear(mesh_, faces, load.at, radius, [&](const SurfacePoint& p) {
        for (std::size_t i = 0; i < 6; ++i) {
            nodeHeat_[static_cast<std::size_t>((*p.triangle)[i])] +=
                p.shape[i] * p.area * load.magnitude * kMilliwatt / area;
        }
    });
    deck_.totalHeat += load.magnitude;
    return std::nullopt;
}

std::optional<std::string> DeckWriter::AddHeatSource(const Load& load) {
    const auto part = std::find_if(parts_.begin(), parts_.end(), [&](const MeshPart& p) { return p.bodyId == load.bodyId; });
    if (!load.bodyId.empty() && part == parts_.end()) {
        return "The part of \"" + load.name + "\" is not in the study. Edit it and choose another one";
    }
    const auto inside = [&](const VolumePoint& p) {
        const auto e = static_cast<std::size_t>(p.element - mesh_.elements.data());
        return load.bodyId.empty() || (e >= part->elements.begin && e < part->elements.end);
    };
    double volume = 0.0;
    ForEachPoint(mesh_, [&](const VolumePoint& p) { volume += inside(p) ? p.volume : 0.0; });
    ForEachPoint(mesh_, [&](const VolumePoint& p) {
        if (!inside(p)) {
            return;
        }
        for (std::size_t i = 0; i < 10; ++i) {
            nodeHeat_[static_cast<std::size_t>((*p.element)[i])] +=
                p.shape[i] * p.volume * load.magnitude * kMilliwatt / volume;
        }
    });
    deck_.totalHeat += load.magnitude;
    return std::nullopt;
}

std::string DeckWriter::AddBearing(const Load& load, const std::vector<int>& faces, const FaceFrame& frame, const Vec3& along) {
    if (load.along == LoadDirection::Face) {
        return "\"" + load.name + "\" needs a direction";
    }
    const auto touch = [&](const Vec3& normal) { return std::max(0.0, -Dot(normal, along)); };
    double sum = 0.0;
    ForEachPoint(mesh_, faces, [&](const SurfacePoint& p) { sum += touch(p.normal) * touch(p.normal) * p.area; });
    if (sum < 1.0e-6 * frame.area) {
        return "\"" + load.name + "\" points along its face. Choose a direction across the axis";
    }
    Pull(faces, [&](const Vec3&, const Vec3& normal) { return Times(normal, -load.magnitude * touch(normal) / sum); });
    return {};
}

std::string DeckWriter::AddMoment(const Load& load, const std::vector<int>& faces, const FaceFrame& frame, const Vec3& along) {
    const auto arm = [&](const Vec3& at) {
        const Vec3 r = Minus(at, frame.center);
        return Minus(r, Times(along, Dot(r, along)));
    };
    double sum = 0.0;
    ForEachPoint(mesh_, faces, [&](const SurfacePoint& p) { sum += Dot(arm(p.at), arm(p.at)) * p.area; });
    if (!(sum > 0.0)) {
        return "\"" + load.name + "\" cannot turn its face";
    }
    Pull(faces, [&](const Vec3& at, const Vec3&) {
        return Times(Cross(along, arm(at)), load.magnitude * kMmPerM / sum);
    });
    return {};
}

void DeckWriter::AddHeatFlow(const Load& load, const std::vector<int>& faces, const FaceFrame& frame) {
    ForEachPoint(mesh_, faces, [&](const SurfacePoint& p) {
        for (std::size_t i = 0; i < 6; ++i) {
            nodeHeat_[static_cast<std::size_t>((*p.triangle)[i])] +=
                p.shape[i] * p.area * load.magnitude * kMilliwatt / frame.area;
        }
    });
    deck_.totalHeat += load.magnitude;
}

std::string DeckWriter::AddLoads() {
    for (const auto& load : study_.loads) {
        if (!Accepts(study_.kind, load.kind)) {
            continue;
        }
        std::vector<int> faces;
        FaceFrame frame;
        if (NeedsFaces(load.kind)) {
            std::string reason;
            auto found = FacesOf(load.name, load.faceIds, reason);
            if (!found) {
                return reason;
            }
            faces = std::move(*found);
            frame = FrameOf(mesh_, faces);
        }
        const Vec3 along = DirectionOf(load, frame);
        const bool needsDirection = load.kind == LoadKind::Force || load.kind == LoadKind::Bearing ||
                                    load.kind == LoadKind::Moment || load.kind == LoadKind::Gravity ||
                                    load.kind == LoadKind::Spin;
        if (needsDirection && Length(along) == 0.0) {
            return "\"" + load.name + "\" needs a direction";
        }
        switch (load.kind) {
        case LoadKind::Force: {
            if (load.along == LoadDirection::Face && Length(frame.normal) < 0.5) {
                return "\"" + load.name + "\" is on a round face, so it needs a direction";
            }
            const Vec3 pull = load.along == LoadDirection::Face ? Times(Unit(frame.normal), -1.0) : along;
            Pull(faces, [&](const Vec3&, const Vec3&) { return Times(pull, load.magnitude / frame.area); });
            break;
        }
        case LoadKind::Pressure:
            Pull(faces, [&](const Vec3&, const Vec3& normal) { return Times(normal, -load.magnitude); });
            break;
        case LoadKind::Bearing:
            if (std::string problem = AddBearing(load, faces, frame, along); !problem.empty()) {
                return problem;
            }
            break;
        case LoadKind::Moment:
            if (std::string problem = AddMoment(load, faces, frame, along); !problem.empty()) {
                return problem;
            }
            break;
        case LoadKind::Gravity:
            PullBody([&](const Vec3&, double density) { return Times(along, load.magnitude * kMmPerM * density * kTonPerMm3); });
            break;
        case LoadKind::Spin: {
            const double speed = load.magnitude * 2.0 * std::numbers::pi / 60.0;
            PullBody([&](const Vec3& at, double density) {
                const Vec3 r = Minus(at, frame.center);
                return Times(Minus(r, Times(along, Dot(r, along))), speed * speed * density * kTonPerMm3);
            });
            break;
        }
        case LoadKind::Warming: warming_ += load.magnitude; break;
        case LoadKind::Temperature:
            for (const int f : faces) {
                for (const int node : mesh_.faces[static_cast<std::size_t>(f)].nodes) {
                    temperatures_[node] = load.magnitude;
                }
            }
            break;
        case LoadKind::HeatFlow: AddHeatFlow(load, faces, frame); break;
        case LoadKind::HeatSpot: {
            if (auto early = AddHeatSpot(load, faces)) {
                return std::move(*early);
            }
            break;
        }
        case LoadKind::Convection: AddConvection(load, faces); break;
        case LoadKind::Preload:
            if (auto reason = Tighten(load, faces, frame); !reason.empty()) {
                return reason;
            }
            break;
        case LoadKind::Wind:
        case LoadKind::FlowSpeed:
        case LoadKind::FlowVolume:
        case LoadKind::Speed:
        case LoadKind::Fan:
        case LoadKind::FlowPressure: break; // Only for flow studies, which have no deck
        case LoadKind::HeatSource: {
            if (auto early = AddHeatSource(load)) {
                return std::move(*early);
            }
            break;
        }
        }
    }
    return {};
}

std::string DeckWriter::Tighten(const Load& load, const std::vector<int>& faces, const FaceFrame& frame) {
    BoltCut cut;
    const auto taken = [this](int node) { return holds_.contains(node) || upperNodes_.contains(node); };
    if (auto reason = CutBolt(mesh_, parts_, faces, frame, taken, cut); !reason.empty()) {
        return "\"" + load.name + "\": " + reason;
    }
    for (const int node : cut.nodes) {
        upperNodes_[node] = nextNode_++;
    }
    upperElements_.insert(cut.upper.begin(), cut.upper.end());
    deck_.bolts.push_back({load.id, std::move(cut.nodes), frame.axis, load.magnitude});
    boltNodes_.push_back(nextNode_++);
    return {};
}

void DeckWriter::Pull(const std::vector<int>& faces, const std::function<Vec3(const Vec3& at, const Vec3& normal)>& force) {
    ForEachPoint(mesh_, faces, [&](const SurfacePoint& p) {
        const Vec3 f = Times(force(p.at, p.normal), p.area);
        for (std::size_t i = 0; i < 6; ++i) {
            auto& sum = deck_.nodeLoads[static_cast<std::size_t>((*p.triangle)[i])];
            sum = Plus(sum, Times(f, p.shape[i]));
        }
    });
}

void DeckWriter::PullBody(const std::function<Vec3(const Vec3& at, double density)>& force) {
    ForEachPlastic([&](const Vec3& at, double volume, const auto& nodes, const auto& shape, double density) {
        const Vec3 f = Times(force(at, density), volume);
        for (std::size_t i = 0; i < nodes.size(); ++i) {
            auto& sum = deck_.nodeLoads[static_cast<std::size_t>(nodes[i])];
            sum = Plus(sum, Times(f, shape[i]));
        }
    });
}

void DeckWriter::AddConvection(const Load& load, const std::vector<int>& faces) {
    ForEachSide(faces, [&](std::size_t element, std::size_t side) {
        // 1 W/(m2 K) is 0.001 mW/(mm2 K).
        films_ << element << ", F" << side << ", " << load.ambient << ", " << load.magnitude * 1.0e-3 << '\n';
    });
}

} // namespace spark3d::simulation
