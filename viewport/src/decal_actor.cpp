#include "decal_actor.hpp"

#include <vtkActor.h>
#include <vtkCell.h>
#include <vtkCellArray.h>
#include <vtkDataArray.h>
#include <vtkFloatArray.h>
#include <vtkImageData.h>
#include <vtkNew.h>
#include <vtkPointData.h>
#include <vtkPoints.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkProperty.h>
#include <vtkTexture.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace spark3d::viewport {

namespace {

void CutTriangles(vtkPolyData* mesh, const std::function<bool(vtkIdType)>& isBelow, vtkDataArray* normalsBelow,
                  const DecalLook& decal, const vtkNew<vtkCellArray>& cells, const vtkNew<vtkPoints>& points,
                  const vtkNew<vtkFloatArray>& normals, const vtkNew<vtkFloatArray>& places) {
    for (vtkIdType cell = 0; cell < mesh->GetNumberOfCells(); ++cell) {
        if (mesh->GetCellType(cell) != VTK_TRIANGLE || !isBelow(cell)) {
            continue;
        }
        auto* corners = mesh->GetCell(cell)->GetPointIds();
        std::array<kernel::Vec3, 3> triangle{};
        std::array<std::array<double, 3>, 3> normal{};
        for (std::size_t i = 0; i < 3; ++i) {
            const vtkIdType point = corners->GetId(static_cast<vtkIdType>(i));
            std::array<double, 3> at{};
            mesh->GetPoint(point, at.data());
            triangle[i] = {at[0], at[1], at[2]};
            if (normalsBelow) {
                normalsBelow->GetTuple(point, normal[i].data());
            }
        }
        if (decal.place.radius <= 0.0 && normalsBelow) { // A curved face can also turn its back to the picture.
            const auto& n = decal.place.normal;
            const double toward = (normal[0][0] + normal[1][0] + normal[2][0]) * n.x + (normal[0][1] + normal[1][1] + normal[2][1]) * n.y +
                                  (normal[0][2] + normal[1][2] + normal[2][2]) * n.z;
            if (toward <= 0.0) {
                continue;
            }
        }
        for (const auto& outline : kernel::CoveredParts(decal.place, triangle)) {
            cells->InsertNextCell(static_cast<int>(outline.size()));
            for (const auto& corner : outline) {
                std::array<double, 3> at{};
                std::array<double, 3> out{};
                for (std::size_t i = 0; i < 3; ++i) {
                    at[0] += corner.shares[i] * triangle[i].x;
                    at[1] += corner.shares[i] * triangle[i].y;
                    at[2] += corner.shares[i] * triangle[i].z;
                    for (std::size_t axis = 0; axis < 3; ++axis) {
                        out[axis] += corner.shares[i] * normal[i][axis];
                    }
                }
                cells->InsertCellPoint(points->InsertNextPoint(at.data()));
                normals->InsertNextTuple(out.data());
                places->InsertNextTuple2(corner.onPicture.u, corner.onPicture.v);
            }
        }
    }
}

vtkNew<vtkTexture> MakeTexture(const std::shared_ptr<const DecalImage>& image, std::size_t row) {
    vtkNew<vtkImageData> pixels;
    pixels->SetDimensions(image->width, image->height, 1);
    pixels->AllocateScalars(VTK_UNSIGNED_CHAR, 4);
    auto* to = static_cast<std::uint8_t*>(pixels->GetScalarPointer());
    for (std::size_t y = 0; y < static_cast<std::size_t>(image->height); ++y) { // VTK starts at the bottom.
        std::copy_n(image->rgba.data() + (static_cast<std::size_t>(image->height) - 1 - y) * row, row, to + y * row);
    }
    vtkNew<vtkTexture> texture;
    texture->SetInputData(pixels);
    texture->SetColorModeToDirectScalars();
    texture->InterpolateOn();
    texture->MipmapOn();
    texture->SetWrap(vtkTexture::ClampToEdge);
    return texture;
}

} // namespace

vtkSmartPointer<vtkActor> MakeDecalActor(vtkPolyData* mesh, const std::function<bool(vtkIdType)>& isBelow, const DecalLook& decal, int layer) {
    const auto& image = decal.image;
    const std::size_t row = image && image->width > 0 ? static_cast<std::size_t>(image->width) * 4 : 0;
    if (row == 0 || image->height <= 0 || image->rgba.size() != row * static_cast<std::size_t>(image->height)) {
        return nullptr;
    }
    vtkNew<vtkPoints> points;
    vtkNew<vtkCellArray> cells;
    vtkNew<vtkFloatArray> normals;
    normals->SetNumberOfComponents(3);
    vtkNew<vtkFloatArray> places;
    places->SetNumberOfComponents(2);
    auto* normalsBelow = mesh->GetPointData()->GetNormals();
    CutTriangles(mesh, isBelow, normalsBelow, decal, cells, points, normals, places);
    if (cells->GetNumberOfCells() == 0) {
        return nullptr;
    }
    vtkNew<vtkPolyData> data;
    data->SetPoints(points);
    data->SetPolys(cells);
    data->GetPointData()->SetTCoords(places);
    if (normalsBelow) {
        data->GetPointData()->SetNormals(normals);
    }

    auto texture = MakeTexture(image, row);

    vtkNew<vtkPolyDataMapper> mapper;
    mapper->SetInputData(data);
    mapper->ScalarVisibilityOff();
    // Above the surface of the body, and below its edges and the selection
    mapper->SetResolveCoincidentTopologyToPolygonOffset();
    mapper->SetRelativeCoincidentTopologyPolygonOffsetParameters(-0.25 - 0.1 * std::min(layer, 8), -0.25 - 0.1 * std::min(layer, 8));

    auto actor = vtkSmartPointer<vtkActor>::New();
    actor->SetMapper(mapper);
    actor->SetTexture(texture);
    actor->PickableOff();
    auto* look = actor->GetProperty();
    look->SetColor(1.0, 1.0, 1.0);
    look->SetInterpolationToGouraud();
    look->SetAmbient(0.35);
    look->SetDiffuse(0.65);
    look->SetSpecular(0.03);
    look->SetOpacity(decal.opacity);
    return actor;
}

} // namespace spark3d::viewport
