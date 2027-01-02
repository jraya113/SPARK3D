#include "step_annotations.hpp"

#include "step_annotation_parts.hpp"
#include "tolerance_signs.hpp"

#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRep_Builder.hxx>
#include <Geom_BSplineCurve.hxx>
#include <NCollection_Array1.hxx>
#include <StepBasic_ConversionBasedUnitAndPlaneAngleUnit.hxx>
#include <StepBasic_LengthMeasureWithUnit.hxx>
#include <StepBasic_MeasureValueMember.hxx>
#include <StepBasic_MeasureWithUnit.hxx>
#include <StepBasic_NamedUnit.hxx>
#include <StepBasic_PlaneAngleMeasureWithUnit.hxx>
#include <StepBasic_SiUnitAndPlaneAngleUnit.hxx>
#include <StepBasic_Unit.hxx>
#include <StepShape_LimitsAndFits.hxx>
#include <StepShape_ToleranceValue.hxx>
#include <TopoDS_Compound.hxx>
#include <XCAFDimTolObjects_DatumObject.hxx>
#include <XCAFDoc_Datum.hxx>
#include <XCAFDoc_DimTolTool.hxx>
#include <XCAFDoc_Dimension.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_GeomTolerance.hxx>
#include <gp_Ax2.hxx>

#include <algorithm>
#include <map>
#include <optional>
#include <utility>

namespace spark3d::io {

namespace {

/// Lines with the corners of `lines`. Null without any.
TopoDS_Shape Drawn(const std::vector<std::vector<Vec3>>& lines) {
    TopoDS_Compound out;
    const BRep_Builder builder;
    builder.MakeCompound(out);
    bool any = false;
    for (const auto& line : lines) {
        std::vector<gp_Pnt> corners;
        for (const auto& p : line) {
            if (corners.empty() || corners.back().Distance(Point(p)) > 1.0e-5) {
                corners.push_back(Point(p));
            }
        }
        if (corners.size() < 2) {
            continue;
        }
        // The writer takes the poles of a curve as the corners of a line.
        const int count = static_cast<int>(corners.size());
        NCollection_Array1<gp_Pnt> poles(1, count);
        NCollection_Array1<double> knots(1, count);
        NCollection_Array1<int> multiplicities(1, count);
        for (int i = 1; i <= count; ++i) {
            poles.SetValue(i, corners[static_cast<std::size_t>(i - 1)]);
            knots.SetValue(i, i);
            multiplicities.SetValue(i, i == 1 || i == count ? 2 : 1);
        }
        const handle<Geom_BSplineCurve> curve = new Geom_BSplineCurve(poles, knots, multiplicities, 1);
        BRepBuilderAPI_MakeEdge edge(curve);
        if (edge.IsDone()) {
            builder.Add(out, edge.Edge());
            any = true;
        }
    }
    return any ? TopoDS_Shape(out) : TopoDS_Shape();
}

Labels LabelsOf(const std::vector<kernel::Shape>& items, const Topology& topology, XCAFDoc_ShapeTool& tool) {
    Labels out;
    for (const auto& item : items) {
        if (const auto label = topology.LabelOf(item, tool); !label.IsNull()) {
            out.Append(label);
        }
    }
    return out;
}

/// `Object` is one of the three classes for sizes, tolerances and datums, which have this in common.
template <typename Object>
void SetLook(Object& object, const StepAnnotation& from, std::size_t place) {
    if (from.hasPlane) {
        const gp_Dir right(from.right.x, from.right.y, from.right.z);
        const gp_Dir up(from.up.x, from.up.y, from.up.z);
        object.SetPlane(gp_Ax2(Point(from.at), right.Crossed(up), right));
        object.SetPointTextAttach(Point(from.at));
    }
    if (const auto drawn = Drawn(from.lines); !drawn.IsNull()) {
        object.SetPresentation(drawn, ToText(WithMark(place, from.text)));
    }
}

void AddSize(const StepAnnotation& from, std::size_t number, const Labels& on, const Labels& to, XCAFDoc_DimTolTool& tool, std::vector<std::string>& grades) {
    auto size = from.size;
    if (size.kind == StepSize::Kind::Angle) { // The writer takes the number as it is, in the unit of the file.
        constexpr double kRadians = 3.14159265358979323846 / 180.0;
        size.value *= kRadians;
        for (auto* bound : {&size.upper, &size.lower}) {
            *bound = *bound ? std::optional(**bound * kRadians) : std::nullopt;
        }
    }
    const handle<XCAFDimTolObjects_DimensionObject> object = new XCAFDimTolObjects_DimensionObject();
    object->SetType(std::find_if(kSizes.begin(), kSizes.end(), [&](const auto& entry) { return entry.first == size.kind; })->second);
    if (size.kind == StepSize::Kind::Angle && to.IsEmpty()) {
        object->SetType(XCAFDimTolObjects_DimensionType_Size_Angular);
    }
    object->SetValue(size.value);
    if (size.upper && size.lower && size.asLimits) {
        object->SetLowerBound(size.value + *size.lower); // Instead of the value
        object->SetUpperBound(size.value + *size.upper);
    } else if (size.upper && size.lower) {
        object->SetUpperTolValue(*size.upper);
        object->SetLowerTolValue(-*size.lower); // As a length below the size
    } else if (!size.fit.empty()) {
        if (SetFit(*object, size.fit)) {
            grades.push_back(size.fit.substr(size.fit.find_first_of("0123456789")));
        } else {
            object->AddDescription(ToText(size.fit), ToText(kNote));
        }
    }
    const int before = static_cast<int>(std::to_string(static_cast<long long>(std::abs(from.size.value))).size());
    object->SetNbOfDecimalPlaces(before, size.decimals);
    if (size.exact || size.reference) {
        object->AddDescription(ToText(size.exact ? kExact : kReference), ToText(""));
    }
    for (const auto& note : size.notes) {
        object->AddDescription(ToText(note), ToText(kNote));
    }
    SetLook(*object, from, number);
    const TDF_Label label = tool.AddDimension();
    tool.SetDimension(on, to, label);
    XCAFDoc_Dimension::Set(label)->SetObject(object);
}

void AddText(const StepAnnotation& from, std::size_t number, const Labels& on, XCAFDoc_DimTolTool& tool) {
    if (from.lines.empty()) {
        return; // Only the lines would be in the file.
    }
    const handle<XCAFDimTolObjects_DimensionObject> object = new XCAFDimTolObjects_DimensionObject();
    object->SetType(on.IsEmpty() ? XCAFDimTolObjects_DimensionType_CommonLabel : XCAFDimTolObjects_DimensionType_DimensionPresentation);
    SetLook(*object, from, number);
    const TDF_Label label = tool.AddDimension();
    if (!on.IsEmpty()) {
        tool.SetDimension(on, Labels(), label);
    }
    XCAFDoc_Dimension::Set(label)->SetObject(object);
}

TDF_Label AddDatum(const handle<XCAFDimTolObjects_DatumObject>& object, const Labels& on, XCAFDoc_DimTolTool& tool) {
    const TDF_Label label = tool.AddDatum();
    tool.SetDatum(on, label);
    XCAFDoc_Datum::Set(label)->SetObject(object);
    return label;
}

void AddTolerance(const StepAnnotation& from, std::size_t number, const Labels& on, const std::map<std::string, Labels>& datums, XCAFDoc_DimTolTool& tool) {
    const auto& tolerance = from.tolerance;
    const handle<XCAFDimTolObjects_GeomToleranceObject> object = new XCAFDimTolObjects_GeomToleranceObject();
    object->SetType(std::find_if(kKinds.begin(), kKinds.end(), [&](const auto& entry) { return entry.first == tolerance.kind; })->second);
    object->SetTypeOfValue(tolerance.diameter ? XCAFDimTolObjects_GeomToleranceTypeValue_Diameter : XCAFDimTolObjects_GeomToleranceTypeValue_None);
    object->SetValue(tolerance.value);
    if (tolerance.condition != MaterialCondition::None) {
        object->SetMaterialRequirementModifier(tolerance.condition == MaterialCondition::Maximum ? XCAFDimTolObjects_GeomToleranceMatReqModif_M
                                                                                                : XCAFDimTolObjects_GeomToleranceMatReqModif_L);
    }
    WriteSigns(tolerance, *object);
    SetLook(*object, from, number);
    const TDF_Label label = tool.AddGeomTolerance();
    tool.SetGeomTolerance(on, label);
    XCAFDoc_GeomTolerance::Set(label)->SetObject(object);
    int place = 0;
    for (const auto& together : tolerance.datums) {
        ++place;
        for (const auto& datum : together) {
            const handle<XCAFDimTolObjects_DatumObject> used = new XCAFDimTolObjects_DatumObject();
            used->SetName(ToText(datum.letter));
            used->SetPosition(place);
            if (datum.condition != MaterialCondition::None) {
                used->AddModifier(datum.condition == MaterialCondition::Maximum ? XCAFDimTolObjects_DatumSingleModif_MaximumMaterialRequirement
                                                                                : XCAFDimTolObjects_DatumSingleModif_LeastMaterialRequirement);
            }
            WriteSigns(datum, *used);
            tool.SetDatumToGeomTol(AddDatum(used, datums.at(datum.letter), tool), label);
        }
    }
}

} // namespace

std::vector<std::string> AddAnnotations(const std::vector<StepAnnotation>& annotations, const std::vector<PartInFile>& parts,
                                        const handle<TDocStd_Document>& document) {
    std::vector<std::string> grades;
    if (annotations.empty()) {
        return grades;
    }
    const auto shapes = XCAFDoc_DocumentTool::ShapeTool(document->Main());
    const auto tool = XCAFDoc_DocumentTool::DimTolTool(document->Main());
    const Topology topology(parts);
    std::map<std::string, Labels> datums;
    // Datums first: the writer takes the look of a datum from the first one with its letter.
    for (std::size_t i = 0; i < annotations.size(); ++i) {
        const auto& annotation = annotations[i];
        const auto on = annotation.kind == StepAnnotation::Kind::Datum ? LabelsOf(annotation.on, topology, *shapes) : Labels();
        if (!on.IsEmpty() && datums.emplace(annotation.text, on).second) {
            const handle<XCAFDimTolObjects_DatumObject> object = new XCAFDimTolObjects_DatumObject();
            object->SetName(ToText(annotation.text));
            SetLook(*object, annotation, i);
            AddDatum(object, on, *tool);
        }
    }
    for (std::size_t i = 0; i < annotations.size(); ++i) {
        const auto& target = annotations[i].target;
        const auto on = annotations[i].kind == StepAnnotation::Kind::Target ? LabelsOf(annotations[i].on, topology, *shapes) : Labels();
        if (!on.IsEmpty()) {
            datums.emplace(target.letter, on); // A datum can have targets alone.
            const handle<XCAFDimTolObjects_DatumObject> object = new XCAFDimTolObjects_DatumObject();
            object->SetName(ToText(target.letter));
            WriteTarget(target, *object);
            SetLook(*object, annotations[i], i);
            AddDatum(object, on, *tool);
        }
    }
    bool hasUnits = false;
    for (std::size_t i = 0; i < annotations.size(); ++i) {
        const auto& annotation = annotations[i];
        const auto on = LabelsOf(annotation.on, topology, *shapes);
        if (!hasUnits && !on.IsEmpty()) {
            // The writer takes the unit of tolerances from the face of a size, and would write them in
            // meters without one. A size that shows nothing leaves only a mark on its face.
            const handle<XCAFDimTolObjects_DimensionObject> nothing = new XCAFDimTolObjects_DimensionObject();
            nothing->SetType(XCAFDimTolObjects_DimensionType_DimensionPresentation);
            Labels first;
            first.Append(on.First());
            const TDF_Label label = tool->AddDimension();
            tool->SetDimension(first, Labels(), label);
            XCAFDoc_Dimension::Set(label)->SetObject(nothing);
            hasUnits = true;
        }
        switch (annotation.kind) {
        case StepAnnotation::Kind::Datum:
            break;
        case StepAnnotation::Kind::Size: {
            const auto to = LabelsOf(annotation.to, topology, *shapes);
            // An angle is between two faces, or the one of a cone.
            const bool fits = annotation.size.kind == StepSize::Kind::Angle || (annotation.size.kind == StepSize::Kind::Distance) != to.IsEmpty();
            if (on.IsEmpty() || !fits || annotation.size.kind == StepSize::Kind::Other) {
                AddText(annotation, i, on, *tool);
            } else {
                AddSize(annotation, i, on, to, *tool, grades);
            }
            break;
        }
        case StepAnnotation::Kind::Tolerance: {
            const auto& used = annotation.tolerance.datums;
            const bool known = std::all_of(used.begin(), used.end(), [&](const auto& together) {
                return std::all_of(together.begin(), together.end(), [&](const auto& datum) { return datums.count(datum.letter) != 0; });
            });
            if (on.IsEmpty() || !known) {
                AddText(annotation, i, on, *tool);
            } else {
                AddTolerance(annotation, i, on, datums, *tool);
            }
            break;
        }
        case StepAnnotation::Kind::Target:
            if (on.IsEmpty()) {
                AddText(annotation, i, on, *tool);
            }
            break;
        case StepAnnotation::Kind::Text:
            AddText(annotation, i, on, *tool);
            break;
        }
    }
    return grades;
}

void CorrectWrittenAnnotations(const handle<StepData_StepModel>& file, const std::vector<std::string>& grades) {
    std::vector<handle<StepShape_LimitsAndFits>> fits;
    std::vector<std::pair<int, handle<StepBasic_MeasureWithUnit>>> replaced;
    for (int i = 1; i <= file->NbEntities(); ++i) {
        const auto& entity = file->Value(i);
        if (const auto fit = handle<StepShape_LimitsAndFits>::DownCast(entity); !fit.IsNull()) {
            fits.push_back(fit);
        } else if (const auto range = handle<StepShape_ToleranceValue>::DownCast(entity); !range.IsNull()) {
            const auto named = [](const handle<Standard_Transient>& bound) -> handle<StepBasic_MeasureWithUnit> {
                const auto measure = handle<StepBasic_MeasureWithUnit>::DownCast(bound);
                if (measure.IsNull() || measure->ValueComponentMember().IsNull()) {
                    return measure;
                }
                const auto unit = measure->UnitComponent().NamedUnit();
                const bool isAngle = !unit.IsNull() && (unit->IsKind(STANDARD_TYPE(StepBasic_SiUnitAndPlaneAngleUnit)) ||
                                                        unit->IsKind(STANDARD_TYPE(StepBasic_ConversionBasedUnitAndPlaneAngleUnit)));
                handle<StepBasic_MeasureWithUnit> out;
                if (isAngle) {
                    out = new StepBasic_PlaneAngleMeasureWithUnit();
                } else {
                    out = new StepBasic_LengthMeasureWithUnit();
                }
                const handle<StepBasic_MeasureValueMember> value = new StepBasic_MeasureValueMember();
                value->SetName(isAngle ? "PLANE_ANGLE_MEASURE" : "LENGTH_MEASURE");
                value->SetReal(measure->ValueComponent());
                out->Init(value, measure->UnitComponent());
                return out;
            };
            replaced.emplace_back(file->Number(range->LowerBound()), named(range->LowerBound()));
            replaced.emplace_back(file->Number(range->UpperBound()), named(range->UpperBound()));
            range->Init(replaced[replaced.size() - 2].second, replaced.back().second);
        }
    }
    for (const auto& [number, measure] : replaced) {
        if (number > 0 && !measure.IsNull()) {
            file->ReplaceEntity(number, measure);
        }
    }
    for (std::size_t i = 0; i < fits.size() && fits.size() == grades.size(); ++i) {
        fits[i]->SetGrade(ToText(grades[i]));
    }
}

} // namespace spark3d::io
