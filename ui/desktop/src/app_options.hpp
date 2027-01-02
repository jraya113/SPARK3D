#pragma once

#include "spark3d/ui/desktop/view_settings.hpp"
#include "theme.hpp"

#include <QDialog>
#include <QStringList>

#include <functional>

namespace spark3d::ui::desktop {

// Settings that the updates read too
inline constexpr const char* kLookForUpdates = "updates/look";
inline constexpr const char* kUpdateReviews = "updates/reviews";

/// What Place Component does with a part from another file
enum class Placing { Ask,
                     Copy, // Into the file of the assembly
                     Link };

/// What the user prefers in every document.
struct AppOptions {
    // General
    bool pointerNote = true;    // What to click next, beside the pointer
    bool listAliases = true;    // The box with the commands that begin with the typed letters
    int aliasPause = 1000;      // Milliseconds before an exact match runs. 0 waits for Enter
    int selectOtherPause = 1000; // Milliseconds before Select Other is offered. 0 never offers it
    int pickReach = 2;          // Pixels beside a line that still pick it
    int recentFiles = 12;
    bool startAtHome = true; // The Home page instead of an empty part
    bool lookForUpdates = true; // Once a day
    bool reviewVersions = false; // Hear of review versions too
    // Save
    bool copyUnsaved = true;
    int copyMinutes = 1;
    // Colors
    ThemeName theme = ThemeName::Light;
    // Display
    int style = 0; // In the list of the View tab
    ViewOptions view;
    bool reverseZoom = false;
    // Sketch
    bool faceSketch = true;       // Turn the view to look straight at a sketch
    bool showConstraints = true;
    bool scaleFirstSize = true; // The first dimension makes the whole sketch that large
    // Assembly
    bool groundFirst = false; // The first part goes to the origin and stays there
    Placing placing = Placing::Ask;
    bool keepLinked = true; // Saved files keep copies of the parts from other files
    bool dragParts = true;    // Dragging a part moves it, without a command
    // New documents
    bool inches = false;

    friend bool operator==(const AppOptions&, const AppOptions&) = default;
};

/// `style` is not read here, because the View tab keeps its own name for it.
[[nodiscard]] AppOptions LoadAppOptions();
void SaveAppOptions(const AppOptions& options);

/// The window with a tab for each part of the options. Apply and OK call `apply`.
class OptionsWindow final : public QDialog {
    Q_OBJECT

public:
    OptionsWindow(const AppOptions& options, const QStringList& styles, std::function<void(const AppOptions&)> apply, QWidget* parent);

private:
    AppOptions options_;
};

} // namespace spark3d::ui::desktop
