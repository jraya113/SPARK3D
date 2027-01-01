#include "bead_look.hpp"

#include <IVtkVTK_ShapeData.hxx>
#include <TopoDS_Face.hxx>

#include <vtkActor.h>
#include <vtkCellArray.h>
#include <vtkCellData.h>
#include <vtkFloatArray.h>
#include <vtkIdList.h>
#include <vtkIdTypeArray.h>
#include <vtkMapper.h>
#include <vtkNew.h>
#include <vtkPointData.h>
#include <vtkPoints.h>
#include <vtkPolyData.h>
#include <vtkShaderProperty.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <string>

namespace spark3d::viewport {

namespace {

using kernel::Vec3;
using kernel::WeldSection;

/// Each ripple is a flat scale with a steep edge that bends back at the sides, as the metal froze behind the arc. It fades
/// before the ripples get narrower than the pixels.
const std::string kShade =
    "  if (beadPlaceVS.z > 0.5) {\n"
    "    float beadAt = beadPlaceVS.x + 0.9 * beadPlaceVS.y * beadPlaceVS.y;\n"
    "    float beadTx = dFdx(beadAt);\n"
    "    float beadTy = dFdy(beadAt);\n"
    "    vec3 beadN = normalize(normalVCVSOutput);\n"
    "    vec3 beadPx = dFdx(vertexVC.xyz);\n"
    "    vec3 beadPy = dFdy(vertexVC.xyz);\n"
    "    vec3 beadUp = cross(beadPy, beadN) * beadTx + cross(beadN, beadPx) * beadTy;\n"
    "    if (dot(beadPx, cross(beadPy, beadN)) < 0.0) { beadUp = -beadUp; }\n"
    "    float beadLong = length(beadUp);\n"
    "    float beadShown = clamp(1.6 - 3.0 * (abs(beadTx) + abs(beadTy)), 0.0, 1.0);\n"
    "    if (beadLong > 0.0 && beadShown > 0.0) {\n"
    "      float beadTurn = 6.2831853 * fract(beadAt);\n"
    "      float beadLean = 0.38 * sin(beadTurn) + 0.16 * sin(2.0 * beadTurn);\n"
    "      normalVCVSOutput = normalize(beadN + beadShown * beadLean * beadUp / beadLong);\n"
    "      float beadLit = 1.0 - 0.28 * beadShown * pow(0.5 + 0.5 * cos(beadTurn), 6.0);\n"
    "      diffuseColor *= beadLit;\n"
    "      ambientColor *= beadLit;\n"
    "    }\n"
    "  }\n";

Vec3 Plus(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 Minus(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 Times(const Vec3& a, double s) { return {a.x * s, a.y * s, a.z * s}; }
double Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

Vec3 PointOf(vtkPolyData* mesh, vtkIdType point) {
    std::array<double, 3> p{};
    mesh->GetPoint(point, p.data());
    return {p[0], p[1], p[2]};
}

/// Where points lie along the runs of a weld.
class BeadPath {
public:
    struct Place {
        double ripples = 0.0;
        double side = 0.0;
        double around = 0.0; // The ripples of the whole run when it closes, or 0
        const WeldSection* section = nullptr;
    };

    explicit BeadPath(const std::vector<WeldSection>& sections) : sections_(sections) {
        double width = 0.0;
        for (const auto& s : sections) {
            width = std::max(width, 2.0 * HalfWidth(s));
        }
        pitch_ = std::clamp(0.28 * width, 0.8, 4.0);
        double along = 0.0;
        for (std::size_t i = 0; i < sections.size(); ++i) {
            along = i > 0 && sections[i].run == sections[i - 1].run ? along : 0.0;
            starts_.push_back(along + 0.5 * sections[i].length);
            along += sections[i].length;
            lengths_[sections[i].run] = along;
        }
    }

    [[nodiscard]] Place At(const Vec3& p) const {
        double least = std::numeric_limits<double>::max();
        std::size_t best = 0;
        for (std::size_t i = 0; i < sections_.size(); ++i) {
            const auto& s = sections_[i];
            const Vec3 d = Minus(p, Plus(s.root, Times(s.throat, s.size)));
            if (const double distance = Dot(d, d); distance < least) {
                least = distance;
                best = i;
            }
        }
        const auto& s = sections_[best];
        const double whole = lengths_.at(s.run);
        // A ring has a whole number of ripples, so that its end meets its start.
        const double count = s.isRing ? std::max(1.0, std::round(whole / pitch_)) : whole / pitch_;
        Place out;
        out.section = &s;
        out.ripples = (starts_[best] + Dot(Minus(p, s.root), s.along)) * count / whole;
        out.around = s.isRing ? count : 0.0;
        const Vec3 middle = Times(Plus(s.toes[0].at, s.toes[1].at), 0.5);
        const Vec3 across = Minus(s.toes[1].at, s.toes[0].at);
        const double half = HalfWidth(s);
        out.side = std::clamp(Dot(Minus(p, middle), across) / (2.0 * half * half), -1.0, 1.0);
        return out;
    }

private:
    static double HalfWidth(const WeldSection& s) {
        const Vec3 across = Minus(s.toes[1].at, s.toes[0].at);
        return std::max(0.5 * std::sqrt(Dot(across, across)), 0.5 * std::max(s.size, 0.1));
    }

    const std::vector<WeldSection>& sections_;
    std::vector<double> starts_; // The middle of each section along its run, in mm
    std::map<int, double> lengths_;
    double pitch_ = 1.0;
};

/// Whether these cells look the way that the throat of the weld points.
bool IsOutside(vtkPolyData* mesh, const std::vector<vtkIdType>& cells, const BeadPath& path) {
    double sum = 0.0;
    double area = 0.0;
    vtkNew<vtkIdList> corners;
    // A few cells tell it, because a face of a bead is either its outside or not.
    const std::size_t step = std::max<std::size_t>(1, cells.size() / 16);
    for (std::size_t i = 0; i < cells.size(); i += step) {
        mesh->GetCellPoints(cells[i], corners);
        if (corners->GetNumberOfIds() != 3) {
            continue;
        }
        const Vec3 a = PointOf(mesh, corners->GetId(0));
        const Vec3 u = Minus(PointOf(mesh, corners->GetId(1)), a);
        const Vec3 v = Minus(PointOf(mesh, corners->GetId(2)), a);
        const Vec3 normal{u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x};
        sum += Dot(normal, path.At(Plus(a, Times(Plus(u, v), 1.0 / 3.0))).section->throat);
        area += std::sqrt(Dot(normal, normal));
    }
    return area > 0.0 && sum > 0.5 * area;
}

/// Points that belong to the end of a ring in one triangle and to its start in another one are there twice.
class PlaceWriter {
public:
    PlaceWriter(vtkPolyData* out, vtkFloatArray* places, const BeadPath& path) : out_(out), places_(places), path_(path) {}

    void Write(vtkIdType cell) {
        vtkNew<vtkIdList> corners;
        out_->GetCellPoints(cell, corners);
        std::vector<BeadPath::Place> at;
        for (vtkIdType i = 0; i < corners->GetNumberOfIds(); ++i) {
            at.push_back(path_.At(PointOf(out_, corners->GetId(i))));
        }
        const auto most = std::ranges::max_element(at, {}, &BeadPath::Place::ripples)->ripples;
        for (vtkIdType i = 0; i < corners->GetNumberOfIds(); ++i) {
            auto place = at[static_cast<std::size_t>(i)];
            const vtkIdType old = corners->GetId(i);
            const bool isNext = place.around > 0.0 && most - place.ripples > 0.5 * place.around;
            const vtkIdType point = isNext ? Twin(old) : old;
            if (isNext) {
                place.ripples += place.around;
                out_->ReplaceCellPoint(cell, old, point);
            }
            places_->InsertTuple3(point, place.ripples, place.side, 1.0);
        }
    }

private:
    vtkIdType Twin(vtkIdType point) {
        const auto [found, isNew] = twins_.try_emplace(point, 0);
        if (isNew) {
            std::array<double, 3> p{};
            out_->GetPoint(point, p.data());
            found->second = out_->GetPoints()->InsertNextPoint(p.data());
            auto* data = out_->GetPointData();
            for (int i = 0; i < data->GetNumberOfArrays(); ++i) {
                if (auto* values = data->GetAbstractArray(i)) {
                    values->InsertNextTuple(point, values);
                }
            }
        }
        return found->second;
    }

    vtkPolyData* out_;
    vtkFloatArray* places_;
    const BeadPath& path_;
    std::map<vtkIdType, vtkIdType> twins_;
};

} // namespace

vtkSmartPointer<vtkPolyData> WithRipples(vtkPolyData* mesh, const std::vector<WeldSection>& sections, const std::vector<TopoDS_Face>& faces,
                                         const std::function<long long(const TopoDS_Face&)>& idOf) {
    auto* parts = vtkArrayDownCast<vtkIdTypeArray>(mesh->GetCellData()->GetArray(IVtkVTK_ShapeData::ARRNAME_SUBSHAPE_IDS()));
    if (sections.empty() || !parts) {
        return mesh;
    }
    std::map<vtkIdType, std::vector<vtkIdType>> cellsOf;
    for (const auto& face : faces) {
        cellsOf[static_cast<vtkIdType>(idOf(face))];
    }
    for (vtkIdType cell = 0; cell < mesh->GetNumberOfCells(); ++cell) {
        if (const auto found = cellsOf.find(parts->GetValue(cell)); found != cellsOf.end()) {
            found->second.push_back(cell);
        }
    }
    const BeadPath path(sections);
    std::erase_if(cellsOf, [&](const auto& entry) { return !IsOutside(mesh, entry.second, path); });
    if (cellsOf.empty()) {
        return mesh;
    }
    auto out = vtkSmartPointer<vtkPolyData>::New();
    out->DeepCopy(mesh);
    out->BuildCells();
    vtkNew<vtkFloatArray> places;
    places->SetName(kBeadPlaces);
    places->SetNumberOfComponents(3);
    places->SetNumberOfTuples(out->GetNumberOfPoints());
    places->Fill(0.0);
    PlaceWriter writer(out, places, path);
    for (const auto& [id, cells] : cellsOf) {
        for (const vtkIdType cell : cells) {
            writer.Write(cell);
        }
    }
    out->GetPointData()->SetTCoords(places);
    return out;
}

bool HasRipples(vtkMapper* mapper) {
    auto* mesh = mapper ? vtkPolyData::SafeDownCast(mapper->GetInputDataObject(0, 0)) : nullptr;
    return mesh && mesh->GetPointData()->HasArray(kBeadPlaces) != 0;
}

void ShadeRipples(vtkActor* actor) {
    if (!HasRipples(actor->GetMapper())) {
        return;
    }
    auto* shaders = actor->GetShaderProperty();
    shaders->AddVertexShaderReplacement("//VTK::Normal::Dec", true, "//VTK::Normal::Dec\nin vec3 tcoord;\nout vec3 beadPlaceVS;\n", false);
    shaders->AddVertexShaderReplacement("//VTK::Normal::Impl", true, "//VTK::Normal::Impl\n  beadPlaceVS = tcoord;\n", false);
    shaders->AddFragmentShaderReplacement("//VTK::Normal::Dec", true, "//VTK::Normal::Dec\nin vec3 beadPlaceVS;\n", false);
    shaders->AddFragmentShaderReplacement("//VTK::Normal::Impl", true, "//VTK::Normal::Impl\n" + kShade, false);
}

} // namespace spark3d::viewport
