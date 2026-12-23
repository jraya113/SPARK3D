#include "spark3d/document/related_parts.hpp"

#include "spark3d/document/component.hpp"
#include "spark3d/kernel/measure.hpp"
#include "spark3d/kernel/related_items.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <set>

namespace spark3d::document {

namespace {

constexpr double kTouching = 1.0e-4; // mm

template <typename Fits>
std::vector<std::string> BodiesThat(const ICommandSession& session, const Fits& fits) {
    std::vector<std::string> out;
    for (const auto& body : session.ListBodies()) {
        if (fits(body)) {
            out.push_back(body.id);
        }
    }
    return out;
}

template <typename Same>
std::vector<std::string> BodiesLike(const ICommandSession& session, std::string_view bodyId, const Same& same) {
    const auto wanted = session.GetBodyShape(bodyId);
    if (!wanted) {
        return {};
    }
    return BodiesThat(session, [&](const BodySummary& body) {
        if (body.id == bodyId) {
            return true;
        }
        const auto shape = session.GetBodyShape(body.id);
        return shape && same(wanted.value, shape.value);
    });
}

/// The space between two boxes. The bodies in them cannot come closer.
double Gap(const kernel::BoundingBox& a, const kernel::BoundingBox& b) {
    const auto along = [](double min, double max, double otherMin, double otherMax) {
        return std::max({0.0, otherMin - max, min - otherMax});
    };
    return std::hypot(along(a.min.x, a.max.x, b.min.x, b.max.x), along(a.min.y, a.max.y, b.min.y, b.max.y),
                      along(a.min.z, a.max.z, b.min.z, b.max.z));
}

} // namespace

std::vector<std::string> SameShapeBodies(const ICommandSession& session, std::string_view bodyId) {
    return BodiesLike(session, bodyId, kernel::IsSameShape);
}

std::vector<std::string> SameVolumeBodies(const ICommandSession& session, std::string_view bodyId) {
    return BodiesLike(session, bodyId, kernel::IsSameVolume);
}

std::vector<std::string> SamePartBodies(const ICommandSession& session, std::string_view bodyId) {
    const auto features = session.ListFeatures();
    const auto* wanted = ComponentOfBody(features, bodyId).component;
    return BodiesThat(session, [&](const BodySummary& body) {
        const auto* component = ComponentOfBody(features, body.id).component;
        return body.id == bodyId || (wanted && component && component->componentFile == wanted->componentFile);
    });
}

std::vector<std::string> JoinedBodies(const ICommandSession& session, std::string_view bodyId) {
    std::set<std::string, std::less<>> joined;
    for (const auto& feature : session.ListFeatures()) {
        if (feature.type == FeatureType::Constraint && IsActive(feature)) {
            if (feature.targetBodyId == bodyId) {
                joined.insert(feature.toolBodyId);
            } else if (feature.toolBodyId == bodyId) {
                joined.insert(feature.targetBodyId);
            }
        }
    }
    return BodiesThat(session, [&](const BodySummary& body) { return body.id != bodyId && joined.contains(body.id); });
}

std::string MakerOf(const ICommandSession& session, std::string_view bodyId, std::string_view itemId) {
    // See FaceRef::id: the first feature of a body is left out of the ID.
    std::string_view rest = itemId;
    if (rest.substr(0, bodyId.size()) != bodyId) {
        return {};
    }
    rest.remove_prefix(bodyId.size());
    for (const std::string_view kind : {"/face/", "/edge/"}) {
        if (rest.starts_with(kind)) {
            rest.remove_prefix(kind.size());
            if (const auto end = rest.find('/'); end != std::string_view::npos) {
                return std::string(rest.substr(0, end));
            }
            for (const auto& feature : session.ListFeatures()) {
                if (feature.outputBodyId == bodyId && IsActive(feature)) {
                    return feature.id;
                }
            }
        }
    }
    return {};
}

std::vector<std::string> BodiesBySize(const ICommandSession& session, double shortest, double longest) {
    return BodiesThat(session, [&](const BodySummary& body) {
        const double side = std::max({body.bounds.SizeX(), body.bounds.SizeY(), body.bounds.SizeZ()});
        return side >= shortest - kTouching && side <= longest + kTouching;
    });
}

std::vector<std::string> BodiesNear(const ICommandSession& session, std::string_view bodyId, double distance) {
    using Kind = kernel::MeasuredItem::Kind;
    const auto from = session.GetBodyShape(bodyId);
    const auto bounds = session.GetBodyBoundingBox(bodyId);
    if (!from || !bounds) {
        return {};
    }
    const double most = distance + kTouching;
    return BodiesThat(session, [&](const BodySummary& body) {
        if (body.id == bodyId || Gap(bounds.value, body.bounds) > most) {
            return false;
        }
        const auto shape = session.GetBodyShape(body.id);
        const auto between = shape ? kernel::MeasureSeparation({from.value, Kind::Body, -1}, {shape.value, Kind::Body, -1})
                                   : kernel::Result<kernel::Separation>::Failure("");
        return between && between.value.distance <= most;
    });
}

} // namespace spark3d::document
