#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/document/document_types.hpp"
#include "spark3d/generators/routes.hpp"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace spark3d::document {

/// How to look things up while a feature is evaluated, or in a finished document.
struct RouteSource {
    std::function<const FeatureNode*(const std::string& id)> sketch; // Null when there is no such sketch
    std::function<std::optional<kernel::EdgeInfo>(const std::string& bodyId, const std::string& edgeId)> edge;
    std::function<kernel::Result<generators::RoutePort>(const std::string& itemId)> port;
};

/// The body that a face or edge with this ID belongs to.
[[nodiscard]] std::string BodyOfItem(const std::string& itemId);

/// Where a route leaves a flat face, or the round edge of an opening.
[[nodiscard]] kernel::Result<generators::RoutePort> PortOf(
    const std::string& itemId, const std::vector<FaceRef>& faces, const std::vector<EdgeRef>& edges);

/// The lines and arcs that a Frame, Pipe or Harness follows: those between the places that it
/// connects, those of its sketches, then its edges.
[[nodiscard]] kernel::Result<std::vector<generators::FrameLine>> RouteLines(
    const FeatureNode& feature, const RouteSource& source);
[[nodiscard]] kernel::Result<std::vector<generators::FrameLine>> RouteLines(
    const FeatureNode& feature, const ICommandSession& session);

/// What the numbers of a Pipe say, and its size when it comes from a standard.
struct PipeChoice {
    generators::PipeSpec spec;
    std::string name;    // "20x2" or "DN 50"
    std::string branch;  // Of its branches, when they have another size
    std::string reduced; // Of the small end of its reducers
    std::optional<generators::HoseSpec> hose;
};
[[nodiscard]] kernel::Result<PipeChoice> PipeOf(const FeatureNode& feature);
/// "Elbow 90 deg DN 50"
[[nodiscard]] std::string PartName(const PipeChoice& choice, const generators::PipePart& part);

/// The pieces that a Pipe is made of, in the order of its bodies.
[[nodiscard]] kernel::Result<generators::PipeRoute> PipeRouteOf(const FeatureNode& feature, const RouteSource& source);
[[nodiscard]] kernel::Result<generators::PipeRoute> PipeRouteOf(const FeatureNode& feature, const ICommandSession& session);

/// What a Pipe is like, without any solids.
struct PipeFacts {
    std::vector<generators::TubeFacts> runs;
    double tightest = 0.0; // Radius of the tightest bend of a hose
};
[[nodiscard]] kernel::Result<PipeFacts> DescribePipe(const FeatureNode& feature, const ICommandSession& session);

[[nodiscard]] generators::HarnessSpec HarnessOf(const FeatureNode& feature);

} // namespace spark3d::document
