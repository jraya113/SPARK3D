#include "spark3d/bim_engines/bim_engines.hpp"

namespace spark3d::bim_engines {

std::unique_ptr<bim::IFeaSolverBridge> MakeFeaBridge() {
    return nullptr;
}

} // namespace spark3d::bim_engines
