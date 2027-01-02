#include "spark3d/ui/shell/program_setup.hpp"

namespace spark3d::ui::shell {

namespace {

ProgramSetup& Setup() {
    static ProgramSetup setup;
    return setup;
}

} // namespace

void SetProgramSetup(const ProgramSetup& setup) { Setup() = setup; }

const ProgramSetup& CurrentSetup() { return Setup(); }

} // namespace spark3d::ui::shell
