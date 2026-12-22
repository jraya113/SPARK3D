#include "actor_cut.hpp"

#include <vtkActor.h>
#include <vtkMapper.h>
#include <vtkPlane.h>
#include <vtkShaderProperty.h>

namespace spark3d::viewport {

void CutActor(vtkActor* actor, vtkPlane* plane) {
    vtkMapper* mapper = actor->GetMapper();
    mapper->RemoveAllClippingPlanes();
    if (!plane) {
        return;
    }
    mapper->AddClippingPlane(plane);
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
