#pragma once

#include "step_annotations.hpp"
#include "step_text.hpp"

#include "spark3d/kernel/occt_shape.hpp"

#include <NCollection_IndexedMap.hxx>
#include <NCollection_Sequence.hxx>
#include <TCollection_HAsciiString.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <XCAFDimTolObjects_DimensionObject.hxx>
#include <XCAFDimTolObjects_GeomToleranceObject.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <gp_Pnt.hxx>

#include <array>
#include <string>
#include <utility>
#include <vector>

// What writing and reading the annotations of a STEP file share.
namespace spark3d::io {

using kernel::Vec3;
using opencascade::handle;
using Labels = NCollection_Sequence<TDF_Label>;
using ShapeMap = NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher>;
using Text = TCollection_HAsciiString;

// The words that AP242 has for sizes without a tolerance.
inline constexpr const char* kExact = "theoretical";
inline constexpr const char* kReference = "auxiliary";
inline constexpr const char* kNote = "dimensional note";

inline gp_Pnt Point(const Vec3& p) { return {p.x, p.y, p.z}; }
inline Vec3 From(const gp_XYZ& p) { return {p.X(), p.Y(), p.Z()}; }
inline handle<Text> ToText(const std::string& text) { return new Text(WithoutSpecialLetters(text).c_str()); }
inline std::string FromText(const handle<Text>& text) { return text.IsNull() ? std::string() : std::string(text->ToCString()); }

inline constexpr std::array kKinds{
    std::pair{ToleranceKind::Straightness, XCAFDimTolObjects_GeomToleranceType_Straightness},
    std::pair{ToleranceKind::Flatness, XCAFDimTolObjects_GeomToleranceType_Flatness},
    std::pair{ToleranceKind::Roundness, XCAFDimTolObjects_GeomToleranceType_CircularityOrRoundness},
    std::pair{ToleranceKind::Cylindricity, XCAFDimTolObjects_GeomToleranceType_Cylindricity},
    std::pair{ToleranceKind::LineProfile, XCAFDimTolObjects_GeomToleranceType_ProfileOfLine},
    std::pair{ToleranceKind::SurfaceProfile, XCAFDimTolObjects_GeomToleranceType_ProfileOfSurface},
    std::pair{ToleranceKind::Angularity, XCAFDimTolObjects_GeomToleranceType_Angularity},
    std::pair{ToleranceKind::Perpendicularity, XCAFDimTolObjects_GeomToleranceType_Perpendicularity},
    std::pair{ToleranceKind::Parallelism, XCAFDimTolObjects_GeomToleranceType_Parallelism},
    std::pair{ToleranceKind::Position, XCAFDimTolObjects_GeomToleranceType_Position},
    std::pair{ToleranceKind::Concentricity, XCAFDimTolObjects_GeomToleranceType_Concentricity},
    std::pair{ToleranceKind::Concentricity, XCAFDimTolObjects_GeomToleranceType_Coaxiality},
    std::pair{ToleranceKind::Symmetry, XCAFDimTolObjects_GeomToleranceType_Symmetry},
    std::pair{ToleranceKind::Runout, XCAFDimTolObjects_GeomToleranceType_CircularRunout},
    std::pair{ToleranceKind::TotalRunout, XCAFDimTolObjects_GeomToleranceType_TotalRunout}};

inline constexpr std::array kSizes{
    std::pair{StepSize::Kind::Distance, XCAFDimTolObjects_DimensionType_Location_LinearDistance},
    std::pair{StepSize::Kind::Length, XCAFDimTolObjects_DimensionType_Size_CurveLength},
    std::pair{StepSize::Kind::Diameter, XCAFDimTolObjects_DimensionType_Size_Diameter},
    std::pair{StepSize::Kind::SphereDiameter, XCAFDimTolObjects_DimensionType_Size_SphericalDiameter},
    std::pair{StepSize::Kind::Radius, XCAFDimTolObjects_DimensionType_Size_Radius},
    std::pair{StepSize::Kind::SphereRadius, XCAFDimTolObjects_DimensionType_Size_SphericalRadius},
    std::pair{StepSize::Kind::Angle, XCAFDimTolObjects_DimensionType_Location_Angular}};

/// False when `fit` is not a class of ISO 286, such as "H7".
bool SetFit(XCAFDimTolObjects_DimensionObject& to, const std::string& fit);
[[nodiscard]] std::string FitOf(const XCAFDimTolObjects_DimensionObject& from);

/// The same faces and edges inside and outside of an XCAF document.
class Topology {
public:
    explicit Topology(const std::vector<PartInFile>& parts);

    /// The label of a face or edge that is outside, or a null label.
    [[nodiscard]] TDF_Label LabelOf(const kernel::Shape& item, XCAFDoc_ShapeTool& tool) const;

    struct Found {
        kernel::Shape item;
        const PartInFile* part = nullptr;
    };
    [[nodiscard]] Found ItemOf(const TopoDS_Shape& inFile) const;
    /// Of the first part
    [[nodiscard]] std::vector<kernel::Shape> AnyFace() const;

private:
    struct Maps {
        const PartInFile* part = nullptr;
        ShapeMap outside;
        ShapeMap inside;
    };
    std::vector<Maps> maps_;
};

} // namespace spark3d::io
