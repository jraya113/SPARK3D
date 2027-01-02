#pragma once

#include <string>

namespace spark3d::ui::shell {

/// How a program that uses the main window differs from SPARK3D. Set it before the window is made.
struct ProgramSetup {
    std::string name = "Spark Designer";
    /// For buildings, as in Spark Build: the Building tab comes first and is always there, the lists of new documents
    /// begin with a building, and so does the menu of the tablet.
    bool buildingsFirst = false;
    /// The releases that are looked for are those of SPARK3D.
    bool offersUpdates = true;
};

void SetProgramSetup(const ProgramSetup& setup);
[[nodiscard]] const ProgramSetup& CurrentSetup();

} // namespace spark3d::ui::shell
