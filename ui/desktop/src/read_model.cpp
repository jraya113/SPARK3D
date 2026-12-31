#include "read_model.hpp"

#include "spark3d/document/component.hpp"

#ifdef SPARK3D_HAS_SKETCH
#include "spark3d/sketch/sketch_editor.hpp"
#include "spark3d/sketch/space_solver.hpp"
#endif

namespace spark3d::ui::desktop {

kernel::Result<document::DocumentState> ReadModel(const std::filesystem::path& file, document::DocumentSession& session,
                                                   const std::filesystem::path& released, bool keepsFaults) {
    auto library = released.empty() ? document::ComponentLibrary() : document::ComponentLibrary::OnlyFrom(released, keepsFaults);
    auto state = document::LoadDocument(file, &library);
    if (!state) {
        return state;
    }
#ifdef SPARK3D_HAS_SKETCH
    session.SetSketchSolver(sketch::SolveConstraints, [](document::SpaceSketch& space) { return sketch::SolveSpaceConstraints(space); });
#endif
    if (const auto loaded = session.LoadState(state.value); !loaded.ok) {
        return kernel::Result<document::DocumentState>::Failure(loaded.error);
    }
    if (const auto fault = library.RefusesFaults() ? document::FirstFault(session.ListFeatures()) : std::string(); !fault.empty()) {
        return kernel::Result<document::DocumentState>::Failure(fault);
    }
    return state;
}

} // namespace spark3d::ui::desktop
