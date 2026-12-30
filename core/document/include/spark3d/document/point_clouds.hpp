#pragma once

#include "spark3d/document/command_session.hpp"

#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document {

/// The record that holds the point clouds of the document.
inline constexpr std::string_view kPointCloudsRecord = "pointClouds";

/// Points of a 3D scanner that are shown beside the model. They stay in their own file, which can be very large.
struct PointCloudLink {
    int id = 0;
    std::string name;
    std::string file;     // As FeatureNode::componentFile
    double unit = 1000.0; // How many mm one unit of the file is
    kernel::Vec3 zero{};  // This place of the file, in mm, comes to the origin of `place`
    kernel::Plane3 place{{0.0, 0.0, 0.0}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}};
    double pointSize = 2.0; // Pixels
    bool visible = true;
};

[[nodiscard]] std::vector<PointCloudLink> ReadPointClouds(const ICommandSession& session);
CommandResult StorePointClouds(ICommandSession& session, const std::vector<PointCloudLink>& clouds);

/// Changes the file names in the records of a document. A saved document names them from its own place.
void NamePointCloudsFrom(std::map<std::string, std::string>& records, const std::filesystem::path& document);
void FindPointClouds(std::map<std::string, std::string>& records, const std::filesystem::path& document);

} // namespace spark3d::document
