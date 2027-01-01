#include "body_looks.hpp"

#include "actor_cut.hpp"
#include "decal_actor.hpp"
#include "view_styles.hpp"

#include <IVtkVTK_ShapeData.hxx>
#include <vtkActor.h>
#include <vtkCell.h>
#include <vtkCellData.h>
#include <vtkIdTypeArray.h>
#include <vtkNew.h>
#include <vtkPointData.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkProperty.h>
#include <vtkRenderer.h>
#include <vtkUnsignedCharArray.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <map>
#include <unordered_set>

namespace spark3d::viewport {

namespace {

/// The finish of Realistic for bodies without one of their own.
const PbrMaterialSpec& PlainFinish() {
    static const PbrMaterialSpec finish{"plain", "Plain", {0.62, 0.67, 0.73}, 0.35, 0.34, 1.0, 0.25, 0.1, {}};
    return finish;
}

} // namespace

void BodyLooks::Set(const std::vector<BodyLook>& looks) {
    looks_.clear();
    for (const auto& look : looks) {
        looks_[look.bodyId] = look;
    }
}

bool BodyLooks::SetFinishLight(LightingPreset preset) {
    if (finishLight_ == preset) {
        return false;
    }
    finishLight_ = preset;
    return true;
}

void BodyLooks::Apply(const std::string& id, BodyRenderEntry& entry) {
    ApplyLook(id, entry);
    entry.opacity = entry.shadedActor->GetProperty()->GetOpacity();
    PaintFaces(id, entry);
    DrawDecals(id, entry);
    Fade(id, entry);
}

void BodyLooks::ApplyLook(const std::string& id, BodyRenderEntry& entry) {
    vtkProperty* prop = entry.shadedActor->GetProperty();
    const auto own = looks_.find(id);
    const bool colored = own != looks_.end() && own->second.color;
    const auto* preset = appearance_;
    if (own != looks_.end()) {
        const auto& wanted = own->second.preset;
        const bool onlyFaces = !colored && wanted.empty() && (!own->second.faces.empty() || !own->second.decals.empty() || own->second.opacity < 1.0);
        preset = onlyFaces ? appearance_ : colored || wanted.empty() || wanted == "default" ? nullptr
                                                                                            : FindMaterialPreset(wanted);
    }
    const FaceLook look = PartsOf(scene_.displayMode).faces;
    const bool isFinish = look == FaceLook::Realistic || (look == FaceLook::Plain && preset);
    ShadeFaces(entry.shadedActor, look, isFinish ? finishLight_ : std::nullopt);
    if (isFinish) {
        ApplyPbrMaterial(prop, preset ? *preset : PlainFinish());
        if (colored) {
            const auto& [red, green, blue] = *own->second.color;
            prop->SetColor(red, green, blue);
        }
        return;
    }
    prop->SetInterpolationToGouraud();
    prop->SetColor(0.76, 0.80, 0.85);
    if (preset) {
        prop->SetColor(preset->baseColorRgb[0], preset->baseColorRgb[1], preset->baseColorRgb[2]);
    }
    prop->SetOpacity(1.0);
    // The light comes from the camera. Together these stay below white, so that a face seen
    // head-on keeps its color and the lines drawn on it stand out.
    prop->SetSpecular(0.05);
    prop->SetSpecularPower(28.0);
    prop->SetDiffuse(0.78);
    prop->SetAmbient(0.20);
    if (scene_.style == SceneStyle::Paper && !preset) {
        // Light bodies on the light background
        prop->SetColor(0.90, 0.92, 0.95);
        prop->SetAmbient(0.60);
        prop->SetDiffuse(0.36);
        prop->SetSpecular(0.02);
    }
    if (colored) {
        const auto& [red, green, blue] = *own->second.color;
        prop->SetColor(red, green, blue);
    }
}

void BodyLooks::PaintFaces(const std::string& id, BodyRenderEntry& entry) {
    if (entry.hasOverlay) {
        return;
    }
    const auto own = looks_.find(id);
    auto* mapper = entry.shadedMapper.Get();
    if (own == looks_.end() || own->second.faces.empty()) {
        mapper->ScalarVisibilityOff();
        return;
    }
    mapper->Update();
    vtkPolyData* mesh = mapper->GetInput();
    const auto* parts = vtkArrayDownCast<vtkIdTypeArray>(mesh->GetCellData()->GetArray(IVtkVTK_ShapeData::ARRNAME_SUBSHAPE_IDS()));
    if (!parts) {
        return;
    }
    const auto bytes = [](const double* color) {
        std::array<unsigned char, 3> made{};
        for (std::size_t i = 0; i < 3; ++i) {
            made[i] = static_cast<unsigned char>(std::lround(255.0 * std::clamp(color[i], 0.0, 1.0)));
        }
        return made;
    };
    std::map<vtkIdType, std::array<unsigned char, 3>> colorOf;
    for (const auto& [face, color] : own->second.faces) {
        if (face >= 0 && face < entry.faceMap.Extent()) {
            colorOf[entry.ivtkShape->GetSubShapeId(entry.faceMap.FindKey(face + 1))] = bytes(color.data());
        }
    }
    const auto rest = bytes(entry.shadedActor->GetProperty()->GetColor());
    vtkNew<vtkUnsignedCharArray> colors;
    colors->SetName("FaceColors");
    colors->SetNumberOfComponents(3);
    colors->SetNumberOfTuples(mesh->GetNumberOfPoints());
    for (vtkIdType i = 0; i < mesh->GetNumberOfPoints(); ++i) {
        colors->SetTypedTuple(i, rest.data());
    }
    // Every face has points of its own, so the color ends at its border.
    for (vtkIdType cell = 0; cell < mesh->GetNumberOfCells(); ++cell) {
        const auto found = colorOf.find(parts->GetValue(cell));
        if (found == colorOf.end()) {
            continue;
        }
        auto* points = mesh->GetCell(cell)->GetPointIds();
        for (vtkIdType i = 0; i < points->GetNumberOfIds(); ++i) {
            colors->SetTypedTuple(points->GetId(i), found->second.data());
        }
    }
    mesh->GetPointData()->AddArray(colors);
    mapper->SetScalarModeToUsePointFieldData();
    mapper->SelectColorArray("FaceColors");
    mapper->SetColorModeToDirectScalars();
    mapper->ScalarVisibilityOn();
}

void BodyLooks::DrawDecals(const std::string& id, BodyRenderEntry& entry) {
    const auto own = looks_.find(id);
    const auto wanted = own == looks_.end() ? std::vector<DecalLook>{} : own->second.decals;
    if (entry.decals == wanted) {
        return;
    }
    for (const auto& actor : entry.decalActors) {
        scene_.renderer->RemoveActor(actor);
    }
    entry.decalActors.clear();
    entry.decalOpacities.clear();
    entry.decals = wanted;
    entry.shadedMapper->Update();
    vtkPolyData* mesh = entry.shadedMapper->GetInput();
    const auto* parts = vtkArrayDownCast<vtkIdTypeArray>(mesh->GetCellData()->GetArray(IVtkVTK_ShapeData::ARRNAME_SUBSHAPE_IDS()));
    for (const auto& decal : parts ? wanted : std::vector<DecalLook>{}) {
        std::unordered_set<vtkIdType> below;
        for (const int face : decal.faces) {
            if (face >= 0 && face < entry.faceMap.Extent()) {
                below.insert(entry.ivtkShape->GetSubShapeId(entry.faceMap.FindKey(face + 1)));
            }
        }
        const auto actor = MakeDecalActor(mesh, [&](vtkIdType cell) { return below.contains(parts->GetValue(cell)); }, decal, static_cast<int>(entry.decalActors.size()));
        if (actor) {
            actor->SetUserMatrix(entry.shadedActor->GetUserMatrix());
            CutActor(actor, scene_.section.AsCut());
            scene_.renderer->AddActor(actor);
            entry.decalActors.push_back(actor);
            entry.decalOpacities.push_back(decal.opacity);
        }
    }
    ShowDecals(id, entry);
}

void BodyLooks::ShowDecals(const std::string& id, const BodyRenderEntry& entry) const {
    const FaceLook look = PartsOf(scene_.displayMode).faces;
    const bool shown = (look == FaceLook::Plain || look == FaceLook::Realistic) && entry.shadedActor->GetVisibility() != 0 && !entry.hasOverlay &&
                       std::find(scene_.ghosts.begin(), scene_.ghosts.end(), id) == scene_.ghosts.end();
    for (const auto& actor : entry.decalActors) {
        actor->SetVisibility(shown ? 1 : 0);
    }
}

void BodyLooks::Fade(const std::string& id, BodyRenderEntry& entry) const {
    const auto own = looks_.find(id);
    const double share = own == looks_.end() ? 1.0 : std::clamp(own->second.opacity, 0.0, 1.0);
    if (share >= 1.0 && !entry.faded) {
        return;
    }
    entry.faded = share < 1.0;
    entry.shadedActor->GetProperty()->SetOpacity(entry.opacity * share);
    if (entry.edgeActor) {
        entry.edgeActor->GetProperty()->SetOpacity(share);
    }
    for (std::size_t i = 0; i < entry.decalActors.size(); ++i) {
        entry.decalActors[i]->GetProperty()->SetOpacity(entry.decalOpacities[i] * share);
    }
}

} // namespace spark3d::viewport
