#pragma once

#include "spark3d/bim/bim_types.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

/// Notes about what has to be changed or decided in a building, which go to other programs as BCF files
namespace spark3d::bim {

/// From where an issue was seen, in meters
struct IssueView {
    Vec3 eye{};
    Vec3 direction{0.0, 1.0, 0.0};
    Vec3 up{0.0, 0.0, 1.0};
    double angle = 60.0;                      // Of the field of view, in degrees
    std::optional<double> height = std::nullopt; // Of what is seen, without perspective

    bool operator==(const IssueView&) const = default;
};

struct IssueComment {
    std::string id;
    std::string date; // As in 2026-01-31T12:00:00Z
    std::string author;
    std::string text;

    bool operator==(const IssueComment&) const = default;
};

struct BuildingIssue {
    std::string id; // As in 7c0c0e0a-0d3a-4c7e-9b52-0f6a7f1c2b11
    std::string title;
    std::string kind; // Such as Clash, Request or Remark
    std::string status = "Open";
    std::string priority;
    std::string assignedTo;
    std::string date;
    std::string author;
    std::string dueDate;
    std::string description;
    std::vector<std::string> parts; // Their IDs
    std::vector<IssueComment> comments;
    std::optional<IssueView> view;
    std::string picture; // A PNG file

    [[nodiscard]] bool IsClosed() const { return status == "Closed" || status == "Resolved" || status == "Done"; }
    bool operator==(const BuildingIssue&) const = default;
};

/// A new ID that no other issue has
[[nodiscard]] std::string NewIssueId();
/// The time now, for the date of an issue
[[nodiscard]] std::string IssueDate();

/// The record of the document that holds the issues, as JSON
inline constexpr std::string_view kIssuesRecord = "buildingIssues";
/// Empty without any issue
[[nodiscard]] std::string WriteIssues(const std::vector<BuildingIssue>& issues);
/// What is damaged is left out.
[[nodiscard]] std::vector<BuildingIssue> ReadIssues(std::string_view text);

/// Takes issues from a file in: known ones get what is in the file, and keep comments that are only here. Gives back
/// how many are new.
std::size_t MergeIssues(std::vector<BuildingIssue>& issues, std::vector<BuildingIssue> others);

} // namespace spark3d::bim
