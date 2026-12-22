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
};

/// The lines and arcs that a Frame, Pipe or Harness follows: those of its sketches, then its edges.
[[nodiscard]] kernel::Result<std::vector<generators::FrameLine>> RouteLines(
    const FeatureNode& feature, const RouteSource& source);
[[nodiscard]] kernel::Result<std::vector<generators::FrameLine>> RouteLines(
    const FeatureNode& feature, const ICommandSession& session);

/// What the numbers of a Pipe say, and its size when it comes from a standard.
struct PipeChoice {
    generators::PipeSpec spec;
    std::string name; // "20x2" or "DN 50"
};
[[nodiscard]] kernel::Result<PipeChoice> PipeOf(const FeatureNode& feature);

[[nodiscard]] generators::HarnessSpec HarnessOf(const FeatureNode& feature);

} // namespace spark3d::document
