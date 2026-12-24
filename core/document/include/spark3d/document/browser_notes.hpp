#pragma once

#include "spark3d/document/command_session.hpp"

#include <array>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document {

/// The record of a session that holds what the model browser adds to the features.
inline constexpr std::string_view kBrowserRecord = "browser";

/// A folder of the model browser. It only tidies up: the order of the features stays as it is.
struct BrowserFolder {
    int id = 0;
    std::string name;
    std::vector<std::string> features; // Their IDs

    bool operator==(const BrowserFolder&) const = default;
};

/// Names, colors and folders that change nothing about the shape of the model.
struct BrowserNotes {
    std::vector<BrowserFolder> folders;
    std::map<std::string, std::string> bodyNames;                // By body ID, only those that the user chose
    std::map<std::string, std::array<double, 3>> bodyColors;     // Red, green and blue from 0 to 1
    std::map<std::string, bool> sketchShown;                     // Only what the user chose, by feature ID
    std::set<std::string> sharedSketches;                        // Stay at the top of the browser, to be used again
    std::set<std::string> sketchDimensions;                      // Sketches that show their sizes on the model

    [[nodiscard]] const BrowserFolder* FolderOf(std::string_view feature) const;
    bool operator==(const BrowserNotes&) const = default;
};

/// Leaves out what is about features and bodies that are gone. An unreadable record counts as empty.
[[nodiscard]] BrowserNotes ReadBrowserNotes(const ICommandSession& session);
/// The text of kBrowserRecord, for a document that is not open yet.
[[nodiscard]] std::string BrowserRecord(const BrowserNotes& notes);
/// One step for Undo.
CommandResult StoreBrowserNotes(ICommandSession& session, const BrowserNotes& notes);

/// The name that people see: "Solid7" for "body_7", or what the user called it.
[[nodiscard]] std::string BodyName(const BrowserNotes& notes, const std::string& bodyId);

/// Whether a feature that is not suppressed uses the sketch.
/// A flat sketch or a 3D sketch
[[nodiscard]] bool IsAnySketch(FeatureType type);
/// The icon of a 3D sketch, which depends on where its curves come from.
[[nodiscard]] const char* IconOfSpaceSketch(const FeatureNode& sketch);
[[nodiscard]] const char* IconOfMeshEdit(const FeatureNode& edit);
[[nodiscard]] bool IsSketchUsed(const std::vector<FeatureNode>& features, std::string_view sketch);
/// A sketch hides once a feature uses it, unless it is shared or someone chose otherwise.
[[nodiscard]] bool IsSketchShown(const BrowserNotes& notes, const std::vector<FeatureNode>& features, std::string_view sketch);

/// Puts features into a new folder, out of any other one. Returns its ID.
int AddFolder(BrowserNotes& notes, const std::string& name, const std::vector<std::string>& features);
/// Puts features into the folder `folder`, or into none when it is 0. Empty folders go.
void MoveToFolder(BrowserNotes& notes, const std::vector<std::string>& features, int folder);

} // namespace spark3d::document
