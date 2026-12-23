#pragma once

#include "spark3d/document/command_session.hpp"

#include <functional>
#include <string>
#include <vector>

// Finds the sizes with which a part meets goals, such as the wall that makes it weigh 200 g. Zero Qt
// dependencies.
namespace spark3d::document {

/// What a goal measures, of the chosen body or of all of them together. In mm, mm², mm³ and grams.
enum class Measure {
    Mass,
    Volume,
    Area,
    SizeX,
    SizeY,
    SizeZ,
    CenterX, // Of mass
    CenterY,
    CenterZ,
    Parameter, // The value of a parameter, which is a formula of the others
};

enum class GoalKind {
    Reach,
    AtMost,
    AtLeast,
    Smallest,
    Largest,
};

struct Goal {
    Measure measure = Measure::Mass;
    GoalKind kind = GoalKind::Reach;
    double value = 0.0; // Not of Smallest and Largest
    std::string parameter{}; // Of Measure::Parameter
};

/// A size that may change between two values.
struct FreeSize {
    std::string featureId{}; // Empty for a parameter of the document
    std::string parameter{}; // Its name, or as in FormulaLink
    double value = 0.0;    // Now
    double least = 0.0;
    double most = 0.0;
};

struct GoalSearch {
    std::vector<FreeSize> sizes;
    std::vector<Goal> goals; // At most one of them is Smallest or Largest
    std::string bodyId{};      // Empty for all bodies
    /// The density of a body in kg/m³.
    std::function<double(const std::string& bodyId)> densityOf;
};

struct GoalResult {
    std::vector<double> sizes; // As in GoalSearch
    std::vector<double> measured; // Of each goal
    std::vector<bool> met; // Always true for Smallest and Largest
    int tries = 0; // How often the model was built

    [[nodiscard]] bool AllMet() const;
};

/// Measures the goals as the model is now.
[[nodiscard]] kernel::Result<std::vector<double>> MeasureGoals(const ICommandSession& session, const GoalSearch& search);

/// Changes a copy of the document until the goals are met or no better sizes turn up, and returns the best
/// ones. Another thread may run this. `onTry` hears how often the model was built and returns false to stop.
[[nodiscard]] kernel::Result<GoalResult> FindSizes(const ICommandSession& session, const GoalSearch& search,
                                                   const std::function<bool(int tries)>& onTry = {});

/// Sets the sizes, in one step for Undo. Sizes with a formula lose it.
CommandResult UseSizes(ICommandSession& session, const std::vector<FreeSize>& sizes, const std::vector<double>& values);

} // namespace spark3d::document
