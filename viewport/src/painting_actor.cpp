#include "painting_actor.hpp"

#include <vtkActor.h>
#include <vtkCellArray.h>
#include <vtkCellData.h>
#include <vtkFloatArray.h>
#include <vtkMath.h>
#include <vtkNew.h>
#include <vtkPointData.h>
#include <vtkPoints.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkProperty.h>
#include <vtkShaderProperty.h>
#include <vtkUnsignedCharArray.h>

#include <cmath>
#include <cstddef>
#include <locale>
#include <sstream>
#include <string>

namespace spark3d::viewport {

namespace {

/// Colors each pixel by the direction in which its surface reflects the view.
std::string StripeShader(double count, bool upright) {
    std::ostringstream code;
    code.imbue(std::locale::classic());
    code << "//VTK::Light::Impl\n"
            "  vec3 stripeRay = cameraParallel != 0 ? vec3(0.0, 0.0, -1.0) : normalize(vertexVC.xyz);\n"
            "  vec3 stripeOut = reflect(stripeRay, normalize(normalVCVSOutput));\n"
         << "  float stripeAt = asin(clamp(stripeOut." << (upright ? 'x' : 'y') << ", -1.0, 1.0)) / 3.14159265 * " << std::fixed
         << count << ";\n"
         // The edge of a stripe is as wide as a pixel, so that it is neither blurred nor jagged.
         << "  float stripeWave = abs(fract(stripeAt) - 0.5) - 0.25;\n"
            "  float stripeEdge = max(fwidth(stripeAt), 1.0e-5);\n"
            "  float stripe = clamp(stripeWave / stripeEdge + 0.5, 0.0, 1.0);\n"
            "  gl_FragData[0].rgb = mix(vec3(0.06), vec3(0.96), stripe);\n";
    return code.str();
}

/// Colors each pixel by what its surface would mirror. The program shares `normalMatrix` with the
/// vertex shader. It turns the model into the view, and used from the other side, back again.
std::string MirrorShader(Surroundings around, double turnDegrees) {
    const double turn = turnDegrees * vtkMath::Pi() / 180.0;
    std::ostringstream code;
    code.imbue(std::locale::classic());
    code << std::fixed
         << "//VTK::Light::Impl\n"
            "  vec3 mirrorRay = cameraParallel != 0 ? vec3(0.0, 0.0, -1.0) : normalize(vertexVC.xyz);\n"
            "  vec3 mirrorWay = normalize(reflect(mirrorRay, normalize(normalVCVSOutput)) * normalMatrix);\n"
         << "  mirrorWay.xy = mat2(" << std::cos(turn) << ", " << -std::sin(turn) << ", " << std::sin(turn) << ", " << std::cos(turn)
         << ") * mirrorWay.xy;\n"
            "  float mirrorAround = atan(mirrorWay.y, mirrorWay.x);\n"
            "  float mirrorUp = asin(clamp(mirrorWay.z, -1.0, 1.0));\n";
    if (around == Surroundings::Studio) {
        // A dark room with a long lamp above, upright lamps at the walls, and a window with four panes
        code << "  vec3 mirrored = mix(vec3(0.05), vec3(0.24), smoothstep(-0.9, 1.0, mirrorWay.z));\n"
                "  float mirrorLamp = 0.0;\n"
                "  if (mirrorWay.z > 0.05) {\n"
                "    vec2 mirrorAt = abs(mirrorWay.xy / mirrorWay.z);\n"
                "    mirrorLamp = (1.0 - smoothstep(1.15, 1.2, mirrorAt.x)) * (1.0 - smoothstep(0.28, 0.32, mirrorAt.y));\n"
                "  }\n"
                "  float mirrorTall = smoothstep(-0.35, -0.32, mirrorUp) * (1.0 - smoothstep(0.62, 0.65, mirrorUp));\n"
                "  for (int i = 0; i < 3; ++i) {\n"
                "    float mirrorSide = abs(mirrorAround - (float(i) * 1.5 - 0.4));\n"
                "    mirrorLamp = max(mirrorLamp, mirrorTall * (1.0 - smoothstep(0.09, 0.11, mirrorSide)));\n"
                "  }\n"
                "  vec2 mirrorPane = abs(vec2(mirrorAround + 1.7, mirrorUp - 0.25));\n"
                "  float mirrorGlass = smoothstep(0.02, 0.03, min(mirrorPane.x, mirrorPane.y)) * (1.0 - smoothstep(0.36, 0.38, max(mirrorPane.x, mirrorPane.y)));\n"
                "  mirrorLamp = max(mirrorLamp, 0.9 * mirrorGlass);\n"
                "  mirrored = mix(mirrored, vec3(1.0, 0.99, 0.96), mirrorLamp);\n";
    } else {
        // A clear sky with the sun, hills at the horizon, and land that gets darker towards the viewer
        code << "  float mirrorHills = 0.05 + 0.035 * sin(mirrorAround * 5.0) + 0.02 * sin(mirrorAround * 13.0 + 1.0);\n"
                "  vec3 mirrored = mix(vec3(0.93, 0.95, 0.97), vec3(0.16, 0.40, 0.76), smoothstep(0.0, 1.1, mirrorUp));\n"
                "  vec3 mirrorSun = normalize(vec3(-0.5, -0.6, 0.62));\n"
                "  mirrored = mix(mirrored, vec3(1.0, 0.98, 0.88), smoothstep(0.985, 0.99, dot(mirrorWay, mirrorSun)));\n"
                "  mirrored = mix(vec3(0.25, 0.33, 0.36), mirrored, smoothstep(mirrorHills - 0.005, mirrorHills + 0.005, mirrorUp));\n"
                "  vec3 mirrorLand = mix(vec3(0.46, 0.42, 0.32), vec3(0.14, 0.12, 0.09), smoothstep(0.0, 1.2, -mirrorUp));\n"
                "  mirrored = mix(mirrorLand, mirrored, smoothstep(-0.004, 0.004, mirrorUp));\n";
    }
    code << "  gl_FragData[0].rgb = mirrored;\n";
    return code.str();
}

} // namespace

vtkSmartPointer<vtkActor> MakePainting(const Painting& painting) {
    if (painting.triangles.empty()) {
        return nullptr;
    }
    const std::size_t count = painting.points.size();
    const bool isSmooth = painting.normals.size() == count;
    const bool hasStripes = painting.stripes > 0.0 && isSmooth;
    const bool isMirror = painting.mirrors != Surroundings::None && isSmooth;
    const bool hasShader = hasStripes || isMirror; // It makes the colors.
    const bool byPoint = painting.pointColors.size() == count;
    if (!hasShader && !byPoint && painting.colors.size() != painting.triangles.size()) {
        return nullptr;
    }
    vtkNew<vtkPoints> points;
    points->SetNumberOfPoints(static_cast<vtkIdType>(painting.points.size()));
    for (std::size_t i = 0; i < painting.points.size(); ++i) {
        points->SetPoint(static_cast<vtkIdType>(i), painting.points[i].data());
    }
    vtkNew<vtkCellArray> cells;
    vtkNew<vtkUnsignedCharArray> colors;
    colors->SetNumberOfComponents(3);
    for (std::size_t i = 0; i < painting.triangles.size(); ++i) {
        cells->InsertNextCell(3);
        for (const auto corner : painting.triangles[i]) {
            cells->InsertCellPoint(static_cast<vtkIdType>(corner));
        }
        if (!hasShader && !byPoint) {
            colors->InsertNextTypedTuple(painting.colors[i].data());
        }
    }
    vtkNew<vtkPolyData> data;
    data->SetPoints(points);
    data->SetPolys(cells);
    if (isSmooth) {
        vtkNew<vtkFloatArray> normals;
        normals->SetNumberOfComponents(3);
        for (const auto& normal : painting.normals) {
            normals->InsertNextTypedTuple(normal.data());
        }
        data->GetPointData()->SetNormals(normals);
    }
    vtkNew<vtkPolyDataMapper> mapper;
    mapper->SetInputData(data);
    if (hasShader) {
        mapper->ScalarVisibilityOff();
    } else if (byPoint) {
        for (const auto& color : painting.pointColors) {
            colors->InsertNextTypedTuple(color.data());
        }
        data->GetPointData()->SetScalars(colors);
        mapper->SetScalarModeToUsePointData();
    } else {
        data->GetCellData()->SetScalars(colors);
        mapper->SetScalarModeToUseCellData();
    }
    // Above the surface of the body, and below its edges and the selection
    mapper->SetResolveCoincidentTopologyToPolygonOffset();
    mapper->SetRelativeCoincidentTopologyPolygonOffsetParameters(-0.5, -0.5);
    auto actor = vtkSmartPointer<vtkActor>::New();
    actor->SetMapper(mapper);
    actor->PickableOff();
    if (isSmooth) {
        actor->GetProperty()->SetInterpolationToPhong();
    } else {
        actor->GetProperty()->SetInterpolationToFlat();
    }
    actor->GetProperty()->SetAmbient(0.6);
    actor->GetProperty()->SetDiffuse(0.45);
    if (hasStripes) {
        actor->GetShaderProperty()->AddFragmentShaderReplacement(
            "//VTK::Light::Impl", true, StripeShader(painting.stripes, painting.uprightStripes), false);
    } else if (isMirror) {
        actor->GetShaderProperty()->AddFragmentShaderReplacement(
            "//VTK::Light::Impl", true, MirrorShader(painting.mirrors, painting.turnDegrees), false);
    }
    return actor;
}

} // namespace spark3d::viewport
