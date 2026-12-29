#include "thread_look.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <GeomAbs_SurfaceType.hxx>
#include <IVtkVTK_ShapeData.hxx>
#include <TopoDS_Face.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax2.hxx>
#include <gp_Cone.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>

#include <vtkActor.h>
#include <vtkCellData.h>
#include <vtkDataObject.h>
#include <vtkFloatArray.h>
#include <vtkIdList.h>
#include <vtkIdTypeArray.h>
#include <vtkNew.h>
#include <vtkPointData.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkShaderProperty.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <numbers>
#include <optional>
#include <string>
#include <utility>

namespace spark3d::viewport {

namespace {

constexpr const char* kAttribute = "threadPlace";
constexpr double kTurn = 2.0 * std::numbers::pi;

/// The groove of ISO 68-1 in turns: half as wide at the surface as 7/8, half as wide at its bottom as 1/4, with walls
/// that lean 30 degrees. `threadGroove` follows the view into it from `from`, moving `way` sideways for each step
/// down, and gives which wall it meets (-1, 1, or 0 for the bottom and the crest) and how deep that is.
const std::string kGroove = "in vec4 threadPlaceVS;\n"
                            "const float threadWide = 0.4375;\n"
                            "const float threadFlat = 0.125;\n"
                            "const float threadDeep = 0.5413;\n"
                            "const float threadSteep = 1.7320508;\n"
                            "vec2 threadGroove(float from, float way) {\n"
                            "  if (abs(from) >= threadWide) { return vec2(0.0, 0.0); }\n"
                            "  float turned = way < 0.0 ? -1.0 : 1.0;\n"
                            "  float u = from * turned;\n"
                            "  float s = min(way * turned, 50.0);\n"
                            "  float slide = 1.0 - threadSteep * s;\n"
                            "  if (slide > 0.0) {\n"
                            "    float down = threadSteep * (u + threadWide) / slide;\n"
                            "    if (u + s * down <= -threadFlat) { return vec2(-turned, down); }\n"
                            "  }\n"
                            "  if (u + s * threadDeep <= threadFlat) { return vec2(0.0, threadDeep); }\n"
                            "  return vec2(turned, threadSteep * (threadWide - u) / (1.0 + threadSteep * s));\n"
                            "}\n";

/// How the turns grow over the picture comes from the direction around the axis itself, which has no jump, unlike
/// its angle. The mean of several places within a pixel keeps small threads from flickering.
const std::string kShade = "  if (threadPlaceVS.w > 0.0) {\n"
                           "    vec2 threadAround = threadPlaceVS.xy;\n"
                           "    float threadSize = max(dot(threadAround, threadAround), 1.0e-6) * 6.2831853;\n"
                           "    float threadTurn = threadPlaceVS.z - atan(threadAround.y, threadAround.x) / 6.2831853;\n"
                           "    vec2 threadDx = dFdx(threadAround);\n"
                           "    vec2 threadDy = dFdy(threadAround);\n"
                           "    float threadTx = dFdx(threadPlaceVS.z) - (threadAround.x * threadDx.y - threadAround.y * threadDx.x) / threadSize;\n"
                           "    float threadTy = dFdy(threadPlaceVS.z) - (threadAround.x * threadDy.y - threadAround.y * threadDy.x) / threadSize;\n"
                           "    vec3 threadN = normalize(normalVCVSOutput);\n"
                           "    vec3 threadPx = dFdx(vertexVC.xyz);\n"
                           "    vec3 threadPy = dFdy(vertexVC.xyz);\n"
                           "    vec3 threadUp = cross(threadPy, threadN) * threadTx + cross(threadN, threadPx) * threadTy;\n"
                           "    if (dot(threadPx, cross(threadPy, threadN)) < 0.0) { threadUp = -threadUp; }\n"
                           "    float threadLong = length(threadUp);\n"
                           "    if (threadLong > 0.0) {\n"
                           "      threadUp /= threadLong;\n"
                           "      vec3 threadEye = cameraParallel == 1 ? vec3(0.0, 0.0, 1.0) : normalize(-vertexVC.xyz);\n"
                           "      float threadWay = -dot(threadEye, threadUp) / max(dot(threadEye, threadN), 0.02);\n"
                           "      float threadStep = min(abs(threadTx) + abs(threadTy), 1.0) / 8.0;\n"
                           "      vec3 threadSum = vec3(0.0);\n"
                           "      float threadDark = 0.0;\n"
                           "      for (int i = 0; i < 8; i++) {\n"
                           "        vec2 threadHit = threadGroove(fract(threadTurn + (float(i) - 3.5) * threadStep) - 0.5, threadWay);\n"
                           "        threadSum += threadHit.x == 0.0 ? threadN : 0.5 * threadN - 0.8660254 * threadHit.x * threadUp;\n"
                           "        threadDark += threadHit.y;\n"
                           "      }\n"
                           // The groove runs out over the last turn, unless the thread goes on to the end of the face.
                           "      float threadLeft = clamp(threadPlaceVS.w - threadPlaceVS.z, 0.0, 1.0);\n"
                           "      normalVCVSOutput = normalize(mix(threadN, threadSum / 8.0, threadLeft));\n"
                           "      float threadLit = 1.0 - threadLeft * 0.30 * threadDark / (8.0 * threadDeep);\n"
                           // Thin lines along the crest, like the edges of a cut thread, until the turns get too narrow for them.
                           "      float threadPixel = 8.0 * threadStep;\n"
                           "      float threadRim = abs(abs(fract(threadTurn) - 0.5) - threadWide) / max(threadPixel, 1.0e-6);\n"
                           "      threadLit *= 1.0 - 0.6 * threadLeft * clamp(1.3 - threadRim, 0.0, 1.0) * clamp(1.5 - 7.0 * threadPixel, 0.0, 1.0);\n"
                           "      diffuseColor *= threadLit;\n"
                           "      ambientColor *= threadLit;\n"
                           "    }\n"
                           "  }\n";

/// The axis of a round face, from the start of its thread on.
std::optional<gp_Ax2> AxisOf(const TopoDS_Face& face, bool fromFarEnd) {
    const BRepAdaptor_Surface surface(face);
    gp_Ax1 axis;
    if (surface.GetType() == GeomAbs_Cylinder) {
        axis = surface.Cylinder().Axis();
    } else if (surface.GetType() == GeomAbs_Cone) {
        axis = surface.Cone().Axis();
    } else {
        return std::nullopt;
    }
    return gp_Ax2(axis.Location(), fromFarEnd ? axis.Direction().Reversed() : axis.Direction());
}

/// Fills in the points of one face.
void PlaceThread(vtkPolyData* mesh, const std::vector<vtkIdType>& points, const document::NotedThread& thread, const gp_Ax2& axis, vtkFloatArray* places) {
    const gp_Vec up(axis.Direction());
    const gp_Vec x(axis.XDirection());
    const gp_Vec y(axis.YDirection());
    const auto from = [&](vtkIdType point) {
        std::array<double, 3> at{};
        mesh->GetPoint(point, at.data());
        return gp_Vec(axis.Location(), gp_Pnt(at[0], at[1], at[2]));
    };
    double start = from(points.front()).Dot(up);
    double end = start;
    for (const vtkIdType point : points) {
        const double along = from(point).Dot(up);
        start = std::min(start, along);
        end = std::max(end, along);
    }
    const double wall = end - start;
    // One that covers the whole face does not run out at its end.
    const double turns = thread.length > 0.0 && thread.length < wall ? thread.length / thread.pitch : wall / thread.pitch + 2.0;
    // Counted from the same place on every face with this axis, so that a thread goes on behind a gap.
    const double turned = kTurn * start / thread.pitch;
    for (const vtkIdType point : points) {
        const gp_Vec at = from(point);
        const double angle = std::atan2(at.Dot(y), at.Dot(x)) * (thread.leftHanded ? -1.0 : 1.0) - turned;
        places->SetTuple4(point, std::cos(angle), std::sin(angle), (at.Dot(up) - start) / thread.pitch, turns);
    }
}

} // namespace

vtkSmartPointer<vtkPolyData> WithThreads(vtkPolyData* mesh, const std::vector<document::NotedThread>& threads,
                                         const std::function<TopoDS_Face(int)>& faceOf, const std::function<long long(const TopoDS_Face&)>& idOf) {
    std::map<vtkIdType, std::pair<const document::NotedThread*, std::vector<vtkIdType>>> pointsOf; // By the number of the cells
    std::map<vtkIdType, TopoDS_Face> faces;
    for (const auto& thread : threads) {
        const TopoDS_Face face = thread.isCut || thread.pitch <= 0.0 ? TopoDS_Face() : faceOf(thread.face);
        if (!face.IsNull()) {
            const auto id = static_cast<vtkIdType>(idOf(face));
            pointsOf[id].first = &thread;
            faces[id] = face;
        }
    }
    auto* parts = vtkArrayDownCast<vtkIdTypeArray>(mesh->GetCellData()->GetArray(IVtkVTK_ShapeData::ARRNAME_SUBSHAPE_IDS()));
    if (pointsOf.empty() || !parts) {
        return mesh;
    }
    vtkNew<vtkIdList> corners;
    for (vtkIdType cell = 0; cell < mesh->GetNumberOfCells(); ++cell) {
        if (const auto found = pointsOf.find(parts->GetValue(cell)); found != pointsOf.end()) {
            mesh->GetCellPoints(cell, corners);
            found->second.second.insert(found->second.second.end(), corners->begin(), corners->end());
        }
    }
    vtkNew<vtkFloatArray> places;
    places->SetName(kThreadPlaces);
    places->SetNumberOfComponents(4);
    places->SetNumberOfTuples(mesh->GetNumberOfPoints());
    places->Fill(0.0);
    for (auto& [id, own] : pointsOf) {
        auto& [thread, points] = own;
        std::sort(points.begin(), points.end());
        points.erase(std::unique(points.begin(), points.end()), points.end());
        if (const auto axis = AxisOf(faces.at(id), thread->fromFarEnd); axis && !points.empty()) {
            PlaceThread(mesh, points, *thread, *axis, places);
        }
    }
    auto out = vtkSmartPointer<vtkPolyData>::New();
    out->ShallowCopy(mesh);
    out->GetPointData()->AddArray(places);
    return out;
}

bool HasThreads(vtkMapper* mapper) {
    auto* mesh = mapper ? vtkPolyData::SafeDownCast(mapper->GetInputDataObject(0, 0)) : nullptr;
    return mesh && mesh->GetPointData()->HasArray(kThreadPlaces) != 0;
}

void ConnectThreads(vtkMapper* mapper) {
    if (auto* own = vtkPolyDataMapper::SafeDownCast(mapper); own && HasThreads(mapper)) {
        own->MapDataArrayToVertexAttribute(kAttribute, kThreadPlaces, vtkDataObject::FIELD_ASSOCIATION_POINTS, -1);
    }
}

void ShadeThreads(vtkActor* actor) {
    if (!HasThreads(actor->GetMapper())) {
        return;
    }
    ConnectThreads(actor->GetMapper());
    auto* shaders = actor->GetShaderProperty();
    shaders->AddVertexShaderReplacement("//VTK::Normal::Dec", true, "//VTK::Normal::Dec\nin vec4 threadPlace;\nout vec4 threadPlaceVS;\n", false);
    shaders->AddVertexShaderReplacement("//VTK::Normal::Impl", true, "//VTK::Normal::Impl\n  threadPlaceVS = threadPlace;\n", false);
    shaders->AddFragmentShaderReplacement("//VTK::Normal::Dec", true, "//VTK::Normal::Dec\n" + kGroove, false);
    shaders->AddFragmentShaderReplacement("//VTK::Normal::Impl", true, "//VTK::Normal::Impl\n" + kShade, false);
}

} // namespace spark3d::viewport
