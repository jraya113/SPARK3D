#include "step_annotations.hpp"

#include "step_callouts.hpp"
#include "step_completion.hpp"
#include "step_text.hpp"
#include "tolerance_signs.hpp"

#include "spark3d/kernel/occt_shape.hpp"

#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRep_Builder.hxx>
#include <Geom_BSplineCurve.hxx>
#include <NCollection_Array1.hxx>
#include <NCollection_IndexedMap.hxx>
#include <NCollection_Sequence.hxx>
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
#include <TCollection_AsciiString.hxx>
#include <TCollection_HAsciiString.hxx>
#include <TDataStd_Name.hxx>
#include <TopExp.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS_Compound.hxx>
#include <XCAFDimTolObjects_DatumObject.hxx>
#include <XCAFDimTolObjects_DimensionObject.hxx>
#include <XCAFDimTolObjects_GeomToleranceObject.hxx>
#include <XCAFDoc_Datum.hxx>
#include <XCAFDoc_DimTolTool.hxx>
#include <XCAFDoc_Dimension.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_GeomTolerance.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <gp_Ax2.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <string_view>
#include <utility>

namespace spark3d::io {

namespace {

using kernel::Vec3;
using opencascade::handle;
using Labels = NCollection_Sequence<TDF_Label>;
using ShapeMap = NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher>;
using Text = TCollection_HAsciiString;

// The words that AP242 has for sizes without a tolerance.
constexpr const char* kExact = "theoretical";
constexpr const char* kReference = "auxiliary";
constexpr const char* kNote = "dimensional note";

gp_Pnt Point(const Vec3& p) { return {p.x, p.y, p.z}; }
Vec3 From(const gp_XYZ& p) { return {p.X(), p.Y(), p.Z()}; }
handle<Text> ToText(const std::string& text) { return new Text(WithoutSpecialLetters(text).c_str()); }
std::string FromText(const handle<Text>& text) { return text.IsNull() ? std::string() : std::string(text->ToCString()); }

constexpr std::array kKinds{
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

constexpr std::array kSizes{
    std::pair{StepSize::Kind::Distance, XCAFDimTolObjects_DimensionType_Location_LinearDistance},
    std::pair{StepSize::Kind::Length, XCAFDimTolObjects_DimensionType_Size_CurveLength},
    std::pair{StepSize::Kind::Diameter, XCAFDimTolObjects_DimensionType_Size_Diameter},
    std::pair{StepSize::Kind::SphereDiameter, XCAFDimTolObjects_DimensionType_Size_SphericalDiameter},
    std::pair{StepSize::Kind::Radius, XCAFDimTolObjects_DimensionType_Size_Radius},
    std::pair{StepSize::Kind::SphereRadius, XCAFDimTolObjects_DimensionType_Size_SphericalRadius},
    std::pair{StepSize::Kind::Angle, XCAFDimTolObjects_DimensionType_Location_Angular}};

struct Zone {
    std::string_view name;
    XCAFDimTolObjects_DimensionFormVariance value;
};
constexpr std::array kZones{
    Zone{"A", XCAFDimTolObjects_DimensionFormVariance_A}, Zone{"B", XCAFDimTolObjects_DimensionFormVariance_B},
    Zone{"C", XCAFDimTolObjects_DimensionFormVariance_C}, Zone{"CD", XCAFDimTolObjects_DimensionFormVariance_CD},
    Zone{"D", XCAFDimTolObjects_DimensionFormVariance_D}, Zone{"E", XCAFDimTolObjects_DimensionFormVariance_E},
    Zone{"EF", XCAFDimTolObjects_DimensionFormVariance_EF}, Zone{"F", XCAFDimTolObjects_DimensionFormVariance_F},
    Zone{"FG", XCAFDimTolObjects_DimensionFormVariance_FG}, Zone{"G", XCAFDimTolObjects_DimensionFormVariance_G},
    Zone{"H", XCAFDimTolObjects_DimensionFormVariance_H}, Zone{"JS", XCAFDimTolObjects_DimensionFormVariance_JS},
    Zone{"J", XCAFDimTolObjects_DimensionFormVariance_J}, Zone{"K", XCAFDimTolObjects_DimensionFormVariance_K},
    Zone{"M", XCAFDimTolObjects_DimensionFormVariance_M}, Zone{"N", XCAFDimTolObjects_DimensionFormVariance_N},
    Zone{"P", XCAFDimTolObjects_DimensionFormVariance_P}, Zone{"R", XCAFDimTolObjects_DimensionFormVariance_R},
    Zone{"S", XCAFDimTolObjects_DimensionFormVariance_S}, Zone{"T", XCAFDimTolObjects_DimensionFormVariance_T},
    Zone{"U", XCAFDimTolObjects_DimensionFormVariance_U}, Zone{"V", XCAFDimTolObjects_DimensionFormVariance_V},
    Zone{"X", XCAFDimTolObjects_DimensionFormVariance_X}, Zone{"Y", XCAFDimTolObjects_DimensionFormVariance_Y},
    Zone{"Z", XCAFDimTolObjects_DimensionFormVariance_Z}, Zone{"ZA", XCAFDimTolObjects_DimensionFormVariance_ZA},
    Zone{"ZB", XCAFDimTolObjects_DimensionFormVariance_ZB}, Zone{"ZC", XCAFDimTolObjects_DimensionFormVariance_ZC}};
constexpr std::array<std::string_view, 20> kGrades{"01", "0", "1", "2", "3", "4", "5", "6", "7", "8",
                                                   "9", "10", "11", "12", "13", "14", "15", "16", "17", "18"};

char Capital(char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c; }
char Small(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

/// False when it is not a class of ISO 286.
bool SetFit(XCAFDimTolObjects_DimensionObject& to, const std::string& fit) {
    const auto digits = std::min(fit.find_first_of("0123456789"), fit.size());
    std::string letters = fit.substr(0, digits);
    const bool isHole = !letters.empty() && letters[0] == Capital(letters[0]);
    std::transform(letters.begin(), letters.end(), letters.begin(), Capital);
    const auto zone = std::find_if(kZones.begin(), kZones.end(), [&](const Zone& z) { return z.name == letters; });
    const auto grade = std::find(kGrades.begin(), kGrades.end(), fit.substr(digits));
    if (zone == kZones.end() || grade == kGrades.end()) {
        return false;
    }
    to.SetClassOfTolerance(isHole, zone->value, static_cast<XCAFDimTolObjects_DimensionGrade>(grade - kGrades.begin()));
    return true;
}

std::string FitOf(const XCAFDimTolObjects_DimensionObject& from) {
    bool isHole = false;
    XCAFDimTolObjects_DimensionFormVariance variance{};
    XCAFDimTolObjects_DimensionGrade grade{};
    if (!from.GetClassOfTolerance(isHole, variance, grade)) {
        return {};
    }
    const auto zone = std::find_if(kZones.begin(), kZones.end(), [&](const Zone& z) { return z.value == variance; });
    const auto index = static_cast<std::size_t>(grade);
    if (zone == kZones.end() || index >= kGrades.size()) {
        return {};
    }
    std::string out(zone->name);
    if (!isHole) {
        std::transform(out.begin(), out.end(), out.begin(), Small);
    }
    return out.append(kGrades[index]);
}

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

/// The same faces and edges inside and outside of an XCAF document.
class Topology {
public:
    explicit Topology(const std::vector<PartInFile>& parts) {
        for (const auto& part : parts) {
            auto& maps = maps_.emplace_back();
            maps.part = &part;
            TopExp::MapShapes(kernel::OcctShape(part.shape), maps.outside);
            TopExp::MapShapes(part.inFile, maps.inside);
        }
    }

    /// The label of a face or edge that is outside, or a null label.
    [[nodiscard]] TDF_Label LabelOf(const kernel::Shape& item, XCAFDoc_ShapeTool& tool) const {
        for (const auto& maps : maps_) {
            const int index = item.IsNull() ? 0 : maps.outside.FindIndex(kernel::OcctShape(item));
            if (index > 0 && index <= maps.inside.Extent()) {
                return tool.AddSubShape(maps.part->label, maps.inside(index));
            }
        }
        return {};
    }

    struct Found {
        kernel::Shape item;
        const PartInFile* part = nullptr;
    };
    [[nodiscard]] Found ItemOf(const TopoDS_Shape& inFile) const {
        for (const auto& maps : maps_) {
            const int index = maps.inside.FindIndex(inFile);
            if (index > 0 && index <= maps.outside.Extent()) {
                return {kernel::FromOcctShape(maps.outside(index)), maps.part};
            }
        }
        return {};
    }

    /// Of the first part
    [[nodiscard]] std::vector<kernel::Shape> AnyFace() const {
        for (int i = 1; !maps_.empty() && i <= maps_.front().outside.Extent(); ++i) {
            if (maps_.front().outside(i).ShapeType() == TopAbs_FACE) {
                return {kernel::FromOcctShape(maps_.front().outside(i))};
            }
        }
        return {};
    }

private:
    struct Maps {
        const PartInFile* part = nullptr;
        ShapeMap outside;
        ShapeMap inside;
    };
    std::vector<Maps> maps_;
};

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

template <typename Object>
void ReadLook(const Object& object, const TopLoc_Location& place, StepAnnotation& to) {
    if (to.text.empty()) {
        to.text = FromText(object.GetPresentationName());
    }
    to.hasPlane = object.HasPlane();
    if (to.hasPlane) {
        const gp_Ax2 plane = object.GetPlane().Transformed(place.Transformation());
        to.at = From(plane.Location().XYZ());
        to.right = From(plane.XDirection().XYZ());
        to.up = From(plane.YDirection().XYZ());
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

std::vector<kernel::Shape> ItemsOf(const Labels& labels, const Topology& topology, TopLoc_Location& place) {
    std::vector<kernel::Shape> out;
    for (const auto& label : labels) {
        const auto found = topology.ItemOf(XCAFDoc_ShapeTool::GetShape(label));
        if (found.part) {
            if (out.empty()) {
                place = found.part->place;
            }
            out.push_back(found.item);
        }
    }
    return out;
}

StepAnnotation ReadSize(const XCAFDimTolObjects_DimensionObject& object, StepAnnotation out) {
    const auto type = object.GetType();
    if (type == XCAFDimTolObjects_DimensionType_CommonLabel || type == XCAFDimTolObjects_DimensionType_DimensionPresentation) {
        out.kind = StepAnnotation::Kind::Text;
        return out;
    }
    auto& size = out.size;
    const auto known = std::find_if(kSizes.begin(), kSizes.end(), [&](const auto& entry) { return entry.second == type; });
    if (known != kSizes.end()) {
        size.kind = known->first;
    } else if (XCAFDimTolObjects_DimensionObject::IsDimensionalLocation(type)) {
        size.kind = StepSize::Kind::Distance; // Such as the one from an outer to an inner side
    } else {
        size.kind = StepSize::Kind::Other;
    }
    out.kind = StepAnnotation::Kind::Size;
    size.value = object.GetValue();
    if (object.IsDimWithRange()) {
        const double low = object.GetLowerBound();
        const double high = object.GetUpperBound();
        size.value = 0.5 * (low + high); // Such a size has no other one
        size.upper = high - size.value;
        size.lower = low - size.value;
        size.asLimits = true;
    } else if (object.IsDimWithPlusMinusTolerance()) {
        size.upper = object.GetUpperTolValue();
        size.lower = -object.GetLowerTolValue();
    } else if (object.IsDimWithClassOfTolerance()) {
        size.fit = FitOf(object);
    }
    // The reader skips the number of decimals, so take as many as the numbers need.
    size.decimals = 0;
    for (const double number : {size.value + (size.asLimits ? *size.upper : 0.0), size.upper.value_or(0.0), size.lower.value_or(0.0)}) {
        while (size.decimals < 4 && std::abs(number - std::round(number * std::pow(10.0, size.decimals)) / std::pow(10.0, size.decimals)) > 1.0e-6) {
            ++size.decimals;
        }
    }
    for (int i = 0; i < object.NbDescriptions(); ++i) {
        const auto text = FromText(object.GetDescription(i));
        if (text == kExact || text == "basic") {
            size.exact = true;
        } else if (text == kReference || text == "reference") {
            size.reference = true;
        } else if (!text.empty()) {
            size.notes.push_back(text);
        }
    }
    for (auto& sign : SizeSigns(object)) {
        size.notes.push_back(std::move(sign));
    }
    return out;
}

bool HasFacesOf(const StepAnnotation& picture, const StepAnnotation& data) {
    const auto isThere = [&picture](const kernel::Shape& item) {
        return std::any_of(picture.on.begin(), picture.on.end(), [&](const auto& face) { return kernel::OcctShape(face).IsSame(kernel::OcctShape(item)); });
    };
    return !data.on.empty() && std::all_of(data.on.begin(), data.on.end(), isThere) && std::all_of(data.to.begin(), data.to.end(), isThere);
}

/// Gives sizes, tolerances and datums the place of their pictures, and texts their words. What is left
/// as a text without words is a picture of something unknown.
void JoinPictures(std::vector<StepAnnotation>& all, const std::map<std::string, Callout>& callouts) {
    using Kind = StepAnnotation::Kind;
    std::vector<StepAnnotation> pictures;
    std::vector<StepAnnotation> data;
    for (auto& one : all) {
        (one.kind == Kind::Text && callouts.contains(one.text) ? pictures : data).push_back(std::move(one));
    }
    const auto look = [](const StepAnnotation& from, StepAnnotation& to) {
        if (from.hasPlane && !to.hasPlane) {
            to.hasPlane = true;
            to.at = from.at;
            to.right = from.right;
            to.up = from.up;
        }
    };
    const auto datum = [&data](const std::string& letter) {
        return std::find_if(data.begin(), data.end(), [&](const auto& one) { return one.kind == Kind::Datum && one.text == letter; });
    };
    for (auto& picture : pictures) {
        const auto& means = callouts.at(picture.text);
        switch (means.kind) {
        case Callout::Kind::Datum:
            if (const auto found = datum(means.text); found == data.end()) {
                picture.kind = Kind::Datum;
                picture.text = means.text;
                data.push_back(std::move(picture));
            } else {
                found->on = found->on.empty() ? picture.on : found->on;
                look(picture, *found);
            }
            break;
        case Callout::Kind::Text:
            if (datum(means.text) == data.end()) { // Not only the letter once more
                picture.text = std::string(kNoteText) + means.text;
                data.push_back(std::move(picture));
            }
            break;
        case Callout::Kind::Size:
        case Callout::Kind::Tolerance: {
            const auto kind = means.kind == Callout::Kind::Size ? Kind::Size : Kind::Tolerance;
            const auto found = std::find_if(data.begin(), data.end(), [&](const auto& one) {
                return one.kind == kind && (one.text == picture.text || (one.text.empty() && !one.hasPlane && HasFacesOf(picture, one)));
            });
            if (found == data.end()) {
                data.push_back(std::move(picture));
            } else {
                found->text = picture.text;
                look(picture, *found);
            }
            break;
        }
        case Callout::Kind::Unknown:
            data.push_back(std::move(picture));
            break;
        }
    }
    all = std::move(data);
}

void PlaceTarget(const TopLoc_Location& place, StepTarget& target) {
    if (target.middle) {
        target.middle = From(Point(*target.middle).Transformed(place.Transformation()).XYZ());
    }
}

/// Adds a text without words, which counts as left out, for each tolerance and datum target of the file
/// that Open CASCADE did not read or read only in part. A picture that is alone already counts for one.
void AddMissing(std::vector<StepAnnotation>& all, const std::map<std::string, Callout>& callouts, const InFile& there, int tolerances, int targets) {
    const auto alone = std::count_if(all.begin(), all.end(), [&](const auto& one) {
        const auto means = one.kind == StepAnnotation::Kind::Text ? callouts.find(one.text) : callouts.end();
        return means != callouts.end() && (means->second.kind == Callout::Kind::Tolerance || means->second.kind == Callout::Kind::Unknown);
    });
    const int unread = std::max(0, there.tolerances - tolerances) + std::max(0, there.targets - targets);
    const int missing = std::max(0, unread - static_cast<int>(alone)) + there.partly;
    all.insert(all.end(), static_cast<std::size_t>(missing), StepAnnotation{});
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
            const bool twoEnds = annotation.size.kind == StepSize::Kind::Distance || annotation.size.kind == StepSize::Kind::Angle;
            const auto to = LabelsOf(annotation.to, topology, *shapes);
            if (on.IsEmpty() || twoEnds == to.IsEmpty() || annotation.size.kind == StepSize::Kind::Other) {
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

namespace {

/// Reads the annotations of a STEP file
class AnnotationReading {
public:
    AnnotationReading(const std::vector<PartInFile>& parts, const handle<Interface_InterfaceModel>& file,
                      std::vector<StepAnnotation>& out, const occ::handle<XCAFDoc_DimTolTool>& tool,
                      const std::map<int, ToleranceInFile>& details)
        : parts_(parts), file_(file), out_(out), tool_(tool), details_(details) {}

    std::vector<StepAnnotation> Run();

private:
    StepAnnotation Start(const TDF_Label& label, TopLoc_Location& place);
    void ReadDimensions();
    void ReadTolerances();
    void AddDetails(int number, StepTolerance& tolerance) const;
    void JoinRows();
    void TakeMarks();

    const std::vector<PartInFile>& parts_;
    const handle<Interface_InterfaceModel>& file_;
    std::vector<StepAnnotation>& out_;
    const occ::handle<XCAFDoc_DimTolTool>& tool_;
    const std::map<int, ToleranceInFile>& details_;
    Topology topology_{parts_};
    Labels labels_;
    std::map<std::string, std::size_t> datums_;
    std::set<std::pair<std::string, int>> targets_;
    int tolerances_ = 0;
};

std::vector<StepAnnotation> AnnotationReading::Run() {
    tool_->GetDatumLabels(labels_);
    ReadDimensions();

    labels_.Clear();
    tool_->GetGeomToleranceLabels(labels_);
    ReadTolerances();
    const auto callouts = ReadCallouts(file_);
    JoinPictures(out_, callouts);
    AddMissing(out_, callouts, CountInFile(file_), tolerances_, static_cast<int>(targets_.size()));
    JoinRows();
    TakeMarks();
    return out_;
}

/// The number that a tolerance has in the file. Open CASCADE keeps its name, which has a mark.
int NumberOf(const TDF_Label& label) {
    handle<TDataStd_Name> name;
    const auto marked = label.FindAttribute(TDataStd_Name::GetID(), name) ? FromMark(TCollection_AsciiString(name->Get()).ToCString()) : std::nullopt;
    return marked ? static_cast<int>(marked->first) : 0;
}

void AnnotationReading::AddDetails(int number, StepTolerance& tolerance) const {
    if (const auto found = details_.find(number); found != details_.end()) {
        tolerance.allAround = tolerance.allAround || found->second.allAround;
        tolerance.each = found->second.each;
        tolerance.outside = found->second.outside;
    }
}

/// A composite frame has one tolerance for each row.
void AnnotationReading::JoinRows() {
    std::set<int> joined;
    // The lowest row first, so that each one has those below it already.
    for (auto row = details_.rbegin(); row != details_.rend(); ++row) {
        const auto find = [&](int number) {
            return std::find_if(out_.begin(), out_.end(), [&](const auto& one) { return number > 0 && one.kind == StepAnnotation::Kind::Tolerance && one.number == number; });
        };
        const auto lower = find(row->first);
        const auto upper = find(row->second.upper);
        if (lower == out_.end() || upper == out_.end() || lower == upper || (!row->second.hasOwnSign && lower->tolerance.kind != upper->tolerance.kind)) {
            continue;
        }
        auto& rows = upper->tolerance.more;
        auto below = std::move(lower->tolerance.more);
        lower->tolerance.more.clear();
        lower->tolerance.hasOwnSign = row->second.hasOwnSign;
        rows.push_back(lower->tolerance);
        rows.insert(rows.end(), below.begin(), below.end());
        joined.insert(row->first);
    }
    std::erase_if(out_, [&](const auto& one) { return one.kind == StepAnnotation::Kind::Tolerance && joined.contains(one.number); });
}

void AnnotationReading::TakeMarks() {
    for (auto& one : out_) {
        one.number = 0;
        if (const auto marked = FromMark(one.text)) {
            one.number = static_cast<int>(marked->first);
            one.text = marked->second;
        }
    }
}

StepAnnotation AnnotationReading::Start(const TDF_Label& label, TopLoc_Location& place) {
    StepAnnotation annotation;
    Labels on;
    Labels to;
    XCAFDoc_DimTolTool::GetRefShapeLabel(label, on, to);
    TopLoc_Location other;
    annotation.to = ItemsOf(to, topology_, other);
    annotation.on = ItemsOf(on, topology_, place);
    return annotation;
}

void AnnotationReading::ReadDimensions() {
    for (const auto& label : labels_) {
        handle<XCAFDoc_Datum> attribute;
        const auto object = label.FindAttribute(XCAFDoc_Datum::GetID(), attribute) ? attribute->GetObject() : nullptr;
        if (object.IsNull() || object->GetName().IsNull()) {
            continue;
        }
        // Every tolerance has a copy of its datums, and only one of them may have a look.
        TopLoc_Location place;
        auto datum = Start(label, place);
        if (object->IsDatumTarget()) {
            datum.kind = StepAnnotation::Kind::Target;
            datum.target = ReadTarget(*object);
            if (targets_.emplace(datum.target.letter, datum.target.number).second) {
                ReadLook(*object, place, datum);
                PlaceTarget(place, datum.target);
                out_.push_back(std::move(datum));
            }
            continue;
        }
        datum.kind = StepAnnotation::Kind::Datum;
        datum.text = FromText(object->GetName());
        ReadLook(*object, place, datum);
        const auto [known, isNew] = datums_.emplace(datum.text, out_.size());
        if (isNew) {
            out_.push_back(std::move(datum));
        } else if (out_[known->second].on.empty() || (!out_[known->second].hasPlane && datum.hasPlane && !datum.on.empty())) {
            out_[known->second] = std::move(datum);
        }
    }

    labels_.Clear();
    tool_->GetDimensionLabels(labels_);
    for (const auto& label : labels_) {
        handle<XCAFDoc_Dimension> attribute;
        const auto object = label.FindAttribute(XCAFDoc_Dimension::GetID(), attribute) ? attribute->GetObject() : nullptr;
        if (object.IsNull()) {
            continue;
        }
        TopLoc_Location place;
        auto size = ReadSize(*object, Start(label, place));
        ReadLook(*object, place, size);
        out_.push_back(std::move(size));
    }
}

void AnnotationReading::ReadTolerances() {
    for (const auto& label : labels_) {
        handle<XCAFDoc_GeomTolerance> attribute;
        const auto object = label.FindAttribute(XCAFDoc_GeomTolerance::GetID(), attribute) ? attribute->GetObject() : nullptr;
        const auto kind = object.IsNull() ? kKinds.end() : std::find_if(kKinds.begin(), kKinds.end(), [&](const auto& entry) {
            return entry.second == object->GetType();
        });
        if (kind == kKinds.end()) {
            continue;
        }
        TopLoc_Location place;
        auto annotation = Start(label, place);
        annotation.kind = StepAnnotation::Kind::Tolerance;
        annotation.number = NumberOf(label);
        auto& tolerance = annotation.tolerance;
        tolerance.kind = kind->first;
        tolerance.diameter = object->GetTypeOfValue() == XCAFDimTolObjects_GeomToleranceTypeValue_Diameter;
        tolerance.value = object->GetValue();
        const auto condition = object->GetMaterialRequirementModifier();
        tolerance.condition = condition == XCAFDimTolObjects_GeomToleranceMatReqModif_M   ? MaterialCondition::Maximum
                              : condition == XCAFDimTolObjects_GeomToleranceMatReqModif_L ? MaterialCondition::Least
                                                                                         : MaterialCondition::None;
        ReadSigns(*object, tolerance);
        AddDetails(annotation.number, tolerance);
        if (tolerance.allOver && annotation.on.empty()) { // It belongs to the part, so any face of it will do.
            annotation.on = topology_.AnyFace();
        }
        Labels used;
        XCAFDoc_DimTolTool::GetDatumWithObjectOfTolerLabels(label, used);
        std::map<int, std::vector<StepDatum>> inOrder;
        for (const auto& datumLabel : used) {
            handle<XCAFDoc_Datum> datumAttribute;
            const auto datum = datumLabel.FindAttribute(XCAFDoc_Datum::GetID(), datumAttribute) ? datumAttribute->GetObject() : nullptr;
            if (datum.IsNull() || datum->GetName().IsNull()) {
                continue;
            }
            StepDatum one{FromText(datum->GetName()), MaterialCondition::None};
            ReadSigns(*datum, one);
            auto& together = inOrder[datum->GetPosition()];
            if (std::none_of(together.begin(), together.end(), [&](const auto& other) { return other.letter == one.letter; })) {
                together.push_back(std::move(one));
            }
        }
        for (auto& [position, together] : inOrder) {
            tolerance.datums.push_back(std::move(together));
        }
        ReadLook(*object, place, annotation);
        out_.push_back(std::move(annotation));
        ++tolerances_;
    }
}

} // namespace

std::vector<StepAnnotation> ReadAnnotations(const std::vector<PartInFile>& parts, const handle<TDocStd_Document>& document,
                                            const handle<Interface_InterfaceModel>& file, const std::map<int, ToleranceInFile>& details) {
    std::vector<StepAnnotation> out;
    const auto tool = XCAFDoc_DocumentTool::DimTolTool(document->Main());
    return AnnotationReading(parts, file, out, tool, details).Run();
}

} // namespace spark3d::io
