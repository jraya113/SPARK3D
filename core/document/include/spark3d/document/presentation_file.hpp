#pragma once

#include "spark3d/document/animation.hpp"
#include "spark3d/document/presentation_step.hpp"
#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/package/package.hpp"

#include <array>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// A presentation shows a part or an assembly that stays in its own file: the parts drawn apart, from
// chosen sides, and in motion. core/package/FILE_FORMAT.md describes the file.
namespace spark3d::document {

/// The newest version that this program reads and writes. Raise it when an older program could misread a new file.
/// A presentation without instructions in its steps is written as kPlainPresentationVersion, which older programs read too.
inline constexpr int kPresentationFileVersion = 3;
inline constexpr int kPlainPresentationVersion = 2;

/// The record of a session that holds the views while a presentation is open, see AllowOnlyRecord.
inline constexpr std::string_view kPresentationRecord = "presentation";

/// Where a view looks from. The same values as viewport::CameraState.
struct PresentationCamera {
    std::array<double, 3> position{};
    std::array<double, 3> focalPoint{};
    std::array<double, 3> viewUp{0.0, 0.0, 1.0};
    double parallelScale = 100.0;
    double viewAngle = 30.0;
    bool parallelProjection = false;
    OtherValues others{};

    friend bool operator==(const PresentationCamera&, const PresentationCamera&) = default;
};

struct PresentationView {
    int id = 0;
    std::string name;
    double spacing = 0.0;                      // Between the parts, in percent of the usual gap. 0 is together
    std::map<std::string, kernel::Vec3> moved; // Bodies moved by hand, from where the spacing puts them
    bool trails = true;                        // Lines from where a part belongs to where it is drawn
    std::vector<std::string> hidden;           // Bodies that are not drawn
    std::optional<PresentationCamera> camera;  // Without one, the whole model is shown from the home side
    Animation animation;
    std::vector<PresentationStep> steps{}; // Of its assembly manual. Empty until the user has made one
    OtherValues others{};
};

/// A body that the model no longer has stays in the views, because it can come back.
struct PresentationViews {
    std::vector<PresentationView> views;

    [[nodiscard]] const PresentationView* Find(int id) const;
    [[nodiscard]] PresentationView* Find(int id);
    /// Appends a copy with an ID of its own, and returns that.
    int Add(PresentationView view);
    /// `wanted` with a number behind it when another view has that name already.
    [[nodiscard]] std::string FreeName(const std::string& wanted) const;
};

/// The views as JSON text, for the record.
[[nodiscard]] std::string SerializeViews(const PresentationViews& views);
[[nodiscard]] kernel::Result<PresentationViews> ParseViews(std::string_view text);

struct PresentationFile {
    std::string model; // Like ComponentFileName. Beside the presentation, both can move together.
    PresentationViews views;
    int shown = 0;                                 // The view to open with
    std::map<std::string, std::string> properties{}; // Like DocumentState::properties, such as the drawing
    OtherValues others{};
    OtherValues otherProperties{}; // Settings that are neither a text, a list nor an object
    /// The presentation whose media and unknown files go along when this one is saved, which can be the file that is
    /// written. LoadPresentation sets it.
    std::filesystem::path filesFrom{};
};

/// Leaves out the media that no step uses. They go into `unused`, and come back from there when a step uses them again, for
/// example after Undo.
[[nodiscard]] kernel::Result<bool> SavePresentation(const PresentationFile& presentation, const std::filesystem::path& path,
                                                    std::vector<package::PackedEntry>* unused = nullptr);
/// Fails on a file that is not a presentation, on a newer version and on incomplete content. Does not
/// look at the model.
[[nodiscard]] kernel::Result<PresentationFile> LoadPresentation(const std::filesystem::path& path);

} // namespace spark3d::document
