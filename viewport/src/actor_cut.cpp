#include "actor_cut.hpp"

#include <vtkActor.h>
#include <vtkMapper.h>
#include <vtkPlane.h>
#include <vtkShaderProperty.h>

namespace spark3d::viewport {

void CutActor(vtkActor* actor, vtkPlane* plane) {
    CutActor(actor, plane ? Cut{{plane}} : Cut{});
}

void CutActor(vtkActor* actor, const Cut& cut) {
    vtkMapper* mapper = actor->GetMapper();
    mapper->RemoveAllClippingPlanes();
    actor->GetShaderProperty()->ClearFragmentShaderReplacement("//VTK::Clip::Impl", true);
    if (cut.planes.empty()) {
        return;
    }
    for (vtkPlane* plane : cut.planes) {
        mapper->AddClippingPlane(plane);
    }
    if (cut.either && cut.planes.size() == 2) {
        // VTK leaves out what any of the planes cuts away.
        actor->GetShaderProperty()->AddFragmentShaderReplacement(
            "//VTK::Clip::Impl", true, "  if (clipDistancesVSOutput[0] < 0.0 && clipDistancesVSOutput[1] < 0.0) discard;\n", false);
    }
    // VTK 9.3 declares the number of planes in both of its shaders. On tablets and phones (OpenGL
    // ES) a whole number is less precise in the second one, and then the two don't fit together:
    // the body is drawn as dark scraps. Asking for the same precision solves it.
    actor->GetShaderProperty()->AddFragmentShaderReplacement("//VTK::System::Dec", true,
                                                             "//VTK::System::Dec\n"
                                                             "#ifdef GL_ES\n"
                                                             "precision highp int;\n"
                                                             "#endif\n",
                                                             false);
}

} // namespace spark3d::viewport
