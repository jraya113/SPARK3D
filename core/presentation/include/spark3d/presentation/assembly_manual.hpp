#pragma once

#include "spark3d/drawing/sheet_graphics.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <array>
#include <functional>
#include <string>
#include <vector>

// An assembly manual with pictures: a page with all parts, then what goes on in each step, with
// arrows, a count of each part and as few words as possible.
namespace spark3d::presentation {

/// Bodies that are the same part.
struct ManualPart {
    std::string name;
    std::vector<std::string> bodies;
    bool isFastener = false; // A screw, a nut or the like
};

struct ManualBody {
    std::string id;
    kernel::Shape shape;
    /// From its place to where the exploded view shows it. It goes on the opposite way. Zero for a part
    /// that is there from the beginning, and for one that is made in its place after others, such as a weld.
    kernel::Vec3 apart{};
    std::vector<std::string> after{};          // Bodies that have to be in place before it, such as those that a screw holds
    std::array<double, 3> color{0.72, 0.76, 0.81}; // Red, green and blue from 0 to 1
};

struct ManualModel {
    std::string title;
    std::vector<ManualPart> parts;  // Every body belongs to one of them.
    std::vector<ManualBody> bodies; // Those that are shown
};

struct ManualStep {
    std::string title;               // Can be empty
    std::vector<std::string> bodies; // What goes on in this step
};

/// Asked with the finished share from 0 to 1. False stops the work.
using ManualProgress = std::function<bool(double done)>;

/// An order in which the parts can go on: no part runs into one that is there already, as far as the
/// exploded view shows a free way, and a screw comes after what it holds. Equal parts go on together, and so
/// do the screws, washers and nuts of a joint. Empty when it was stopped.
[[nodiscard]] std::vector<ManualStep> PlanSteps(const ManualModel& model, const ManualProgress& goesOn = {});

/// Steps that were made before, for the model as it is now: without bodies that are gone, and with the new
/// ones in steps of their own at the end. `planned` is the result of PlanSteps.
[[nodiscard]] std::vector<ManualStep> UpdatedSteps(std::vector<ManualStep> steps, const std::vector<ManualStep>& planned);

struct ManualLayout {
    double width = 210.0; // Of the paper, in mm
    double height = 297.0;
    int stepsOnPage = 2; // 1, 2, 4 or 6
    bool partsPage = true;
    bool finished = true; // A last picture with everything in place
    bool shaded = true;   // Otherwise lines only
    drawing::Frame view = drawing::FrameOf(drawing::StandardView::Isometric);
    std::string partsTitle = "Parts";
    std::string finishedTitle = "Finished";
};

/// The pages, ready for a PDF file or the printer. Fails without steps, and when it was stopped.
[[nodiscard]] kernel::Result<std::vector<drawing::SheetGraphics>> DrawManual(const ManualModel& model, const std::vector<ManualStep>& steps,
                                                                            const ManualLayout& layout, const ManualProgress& goesOn = {});

} // namespace spark3d::presentation
