#include "tolerance_signs.hpp"

#include <StepData_UndefinedEntity.hxx>
#include <StepDimTol_DatumReferenceCompartment.hxx>
#include <StepDimTol_DatumReferenceElement.hxx>
#include <StepDimTol_DatumTarget.hxx>
#include <StepDimTol_DatumReferenceModifier.hxx>
#include <StepDimTol_GeometricTolerance.hxx>
#include <StepDimTol_NonUniformZoneDefinition.hxx>
#include <TCollection_HAsciiString.hxx>
#include <XCAFDimTolObjects_DatumObject.hxx>
#include <XCAFDimTolObjects_DimensionObject.hxx>
#include <XCAFDimTolObjects_GeomToleranceObject.hxx>

#include <gp_Ax2.hxx>

#include <algorithm>
#include <array>
#include <set>
#include <string_view>
#include <utility>

namespace spark3d::io {

namespace {

using opencascade::handle;

constexpr std::array kTolerances{
    std::pair{"(F)", XCAFDimTolObjects_GeomToleranceModif_Free_State},
    std::pair{"(T)", XCAFDimTolObjects_GeomToleranceModif_Tangent_Plane},
    std::pair{"(R)", XCAFDimTolObjects_GeomToleranceModif_Reciprocity_Requirement},
    std::pair{"(ST)", XCAFDimTolObjects_GeomToleranceModif_Statistical_Tolerance},
    std::pair{"CZ", XCAFDimTolObjects_GeomToleranceModif_Common_Zone},
    std::pair{"NC", XCAFDimTolObjects_GeomToleranceModif_Not_Convex},
    std::pair{"ACS", XCAFDimTolObjects_GeomToleranceModif_Any_Cross_Section},
    std::pair{"LE", XCAFDimTolObjects_GeomToleranceModif_Line_Element},
    std::pair{"MD", XCAFDimTolObjects_GeomToleranceModif_Major_Diameter},
    std::pair{"LD", XCAFDimTolObjects_GeomToleranceModif_Minor_Diameter},
    std::pair{"PD", XCAFDimTolObjects_GeomToleranceModif_Pitch_Diameter},
    std::pair{"EACH RADIAL ELEMENT", XCAFDimTolObjects_GeomToleranceModif_Each_Radial_Element},
    std::pair{"SEP REQT", XCAFDimTolObjects_GeomToleranceModif_Separate_Requirement}};

constexpr std::array kDatums{
    std::pair{"(F)", XCAFDimTolObjects_DatumSingleModif_FreeState},
    std::pair{"(TR)", XCAFDimTolObjects_DatumSingleModif_Translation},
    std::pair{"[ACS]", XCAFDimTolObjects_DatumSingleModif_AnyCrossSection},
    std::pair{"[ALS]", XCAFDimTolObjects_DatumSingleModif_Any_LongitudinalSection},
    std::pair{"[BSC]", XCAFDimTolObjects_DatumSingleModif_Basic},
    std::pair{"[CF]", XCAFDimTolObjects_DatumSingleModif_ContactingFeature},
    std::pair{"[DV]", XCAFDimTolObjects_DatumSingleModif_DistanceVariable},
    std::pair{"[SL]", XCAFDimTolObjects_DatumSingleModif_Line},
    std::pair{"[PL]", XCAFDimTolObjects_DatumSingleModif_Plane},
    std::pair{"[PT]", XCAFDimTolObjects_DatumSingleModif_Point},
    std::pair{"[MD]", XCAFDimTolObjects_DatumSingleModif_MajorDiameter},
    std::pair{"[LD]", XCAFDimTolObjects_DatumSingleModif_MinorDiameter},
    std::pair{"[PD]", XCAFDimTolObjects_DatumSingleModif_PitchDiameter},
    std::pair{"[><]", XCAFDimTolObjects_DatumSingleModif_Orientation},
    std::pair{"[x]", XCAFDimTolObjects_DatumSingleModif_DegreeOfFreedomConstraintX},
    std::pair{"[y]", XCAFDimTolObjects_DatumSingleModif_DegreeOfFreedomConstraintY},
    std::pair{"[z]", XCAFDimTolObjects_DatumSingleModif_DegreeOfFreedomConstraintZ},
    std::pair{"[u]", XCAFDimTolObjects_DatumSingleModif_DegreeOfFreedomConstraintU},
    std::pair{"[v]", XCAFDimTolObjects_DatumSingleModif_DegreeOfFreedomConstraintV},
    std::pair{"[w]", XCAFDimTolObjects_DatumSingleModif_DegreeOfFreedomConstraintW}};

constexpr std::array kMeasured{
    std::pair{"(P)", XCAFDimTolObjects_DatumModifWithValue_Projected},
    std::pair{"[DIST]", XCAFDimTolObjects_DatumModifWithValue_Distance},
    std::pair{"[DIA]", XCAFDimTolObjects_DatumModifWithValue_CircularOrCylindrical},
    std::pair{"[SDIA]", XCAFDimTolObjects_DatumModifWithValue_Spherical}};

constexpr std::array kSizes{
    std::pair{"CR", XCAFDimTolObjects_DimensionModif_ControlledRadius},
    std::pair{"(SQ)", XCAFDimTolObjects_DimensionModif_Square},
    std::pair{"(ST)", XCAFDimTolObjects_DimensionModif_StatisticalTolerance},
    std::pair{"(CF)", XCAFDimTolObjects_DimensionModif_ContinuousFeature},
    std::pair{"(LP)", XCAFDimTolObjects_DimensionModif_TwoPointSize},
    std::pair{"(LS)", XCAFDimTolObjects_DimensionModif_LocalSizeDefinedBySphere},
    std::pair{"(GG)", XCAFDimTolObjects_DimensionModif_LeastSquaresAssociationCriterion},
    std::pair{"(GX)", XCAFDimTolObjects_DimensionModif_MaximumInscribedAssociation},
    std::pair{"(GN)", XCAFDimTolObjects_DimensionModif_MinimumCircumscribedAssociation},
    std::pair{"(CC)", XCAFDimTolObjects_DimensionModif_CircumferenceDiameter},
    std::pair{"(CA)", XCAFDimTolObjects_DimensionModif_AreaDiameter},
    std::pair{"(CV)", XCAFDimTolObjects_DimensionModif_VolumeDiameter},
    std::pair{"(SX)", XCAFDimTolObjects_DimensionModif_MaximumSize},
    std::pair{"(SN)", XCAFDimTolObjects_DimensionModif_MinimumSize},
    std::pair{"(SA)", XCAFDimTolObjects_DimensionModif_AverageSize},
    std::pair{"(SM)", XCAFDimTolObjects_DimensionModif_MedianSize},
    std::pair{"(SD)", XCAFDimTolObjects_DimensionModif_MidRangeSize},
    std::pair{"(SR)", XCAFDimTolObjects_DimensionModif_RangeOfSizes},
    std::pair{"ANY PART OF THE LENGTH", XCAFDimTolObjects_DimensionModif_AnyRestrictedPortionOfFeature},
    std::pair{"ACS", XCAFDimTolObjects_DimensionModif_AnyCrossSection},
    std::pair{"SCS", XCAFDimTolObjects_DimensionModif_SpecificFixedCrossSection},
    std::pair{"CT", XCAFDimTolObjects_DimensionModif_CommonTolerance},
    std::pair{"(F)", XCAFDimTolObjects_DimensionModif_FreeStateCondition},
    std::pair{"BETWEEN", XCAFDimTolObjects_DimensionModif_Between}};

template <typename Table>
std::vector<std::string> Names(const Table& table) {
    std::vector<std::string> out;
    for (const auto& entry : table) {
        out.emplace_back(entry.first);
    }
    return out;
}

/// The signs in the order of the table, so that a file always gives the same text.
template <typename Table, typename Values>
std::vector<std::string> SignsOf(const Table& table, const Values& values) {
    std::vector<std::string> out;
    for (const auto& [sign, value] : table) {
        if (std::find(values.begin(), values.end(), value) != values.end()) {
            out.emplace_back(sign);
        }
    }
    return out;
}

template <typename Table>
auto Find(const Table& table, const std::string& sign) {
    return std::find_if(table.begin(), table.end(), [&](const auto& entry) { return entry.first == sign; });
}

bool IsUnreadTolerance(const handle<Standard_Transient>& entity) {
    for (auto part = handle<StepData_UndefinedEntity>::DownCast(entity); !part.IsNull(); part = part->IsComplex() ? part->Next() : nullptr) {
        if (std::string_view(part->StepType()) == "GEOMETRIC_TOLERANCE") {
            return true;
        }
    }
    return false;
}

} // namespace

std::vector<std::string> ToleranceSigns() { return Names(kTolerances); }
std::vector<std::string> DatumSigns() { return Names(kDatums); }

void ReadSigns(const XCAFDimTolObjects_GeomToleranceObject& from, StepTolerance& to) {
    const auto values = from.GetModifiers();
    const auto has = [&](XCAFDimTolObjects_GeomToleranceModif value) { return std::find(values.begin(), values.end(), value) != values.end(); };
    to.signs = SignsOf(kTolerances, values);
    to.allAround = has(XCAFDimTolObjects_GeomToleranceModif_All_Around);
    to.allOver = has(XCAFDimTolObjects_GeomToleranceModif_All_Over);
    if (to.condition == MaterialCondition::None) {
        to.condition = has(XCAFDimTolObjects_GeomToleranceModif_Maximum_Material_Requirement) ? MaterialCondition::Maximum
                       : has(XCAFDimTolObjects_GeomToleranceModif_Least_Material_Requirement) ? MaterialCondition::Least
                                                                                              : MaterialCondition::None;
    }
    to.sphere = from.GetTypeOfValue() == XCAFDimTolObjects_GeomToleranceTypeValue_SphericalDiameter;
    to.diameter = to.diameter || to.sphere;
    const double zone = from.GetValueOfZoneModifier();
    if (from.GetZoneModifier() == XCAFDimTolObjects_GeomToleranceZoneModif_Projected) {
        to.projected = zone;
    } else if (from.GetZoneModifier() == XCAFDimTolObjects_GeomToleranceZoneModif_Runout && zone > 0.0) { // Open CASCADE writes 0 for every round zone.
        to.runoutAngle = zone;
    }
    if (from.GetMaxValueModifier() > 0.0) {
        to.largest = from.GetMaxValueModifier();
    }
}

void ReadSigns(const XCAFDimTolObjects_DatumObject& from, StepDatum& to) {
    const auto values = from.GetModifiers();
    const auto has = [&](XCAFDimTolObjects_DatumSingleModif value) { return std::find(values.begin(), values.end(), value) != values.end(); };
    to.signs = SignsOf(kDatums, values);
    to.condition = has(XCAFDimTolObjects_DatumSingleModif_MaximumMaterialRequirement) ? MaterialCondition::Maximum
                   : has(XCAFDimTolObjects_DatumSingleModif_LeastMaterialRequirement) ? MaterialCondition::Least
                                                                                      : MaterialCondition::None;
    XCAFDimTolObjects_DatumModifWithValue kind = XCAFDimTolObjects_DatumModifWithValue_None;
    double value = 0.0;
    from.GetModifierWithValue(kind, value);
    for (const auto& [sign, known] : kMeasured) {
        if (known == kind) {
            to.measured = StepSignValue{sign, value};
        }
    }
}

StepTarget ReadTarget(XCAFDimTolObjects_DatumObject& from) {
    StepTarget out;
    out.letter = from.GetName()->ToCString();
    out.number = from.GetDatumTargetNumber();
    switch (from.GetDatumTargetType()) {
    case XCAFDimTolObjects_DatumTargetType_Point: out.kind = StepTarget::Kind::Point; break;
    case XCAFDimTolObjects_DatumTargetType_Line: out.kind = StepTarget::Kind::Line; break;
    case XCAFDimTolObjects_DatumTargetType_Rectangle: out.kind = StepTarget::Kind::Rectangle; break;
    case XCAFDimTolObjects_DatumTargetType_Circle: out.kind = StepTarget::Kind::Circle; break;
    case XCAFDimTolObjects_DatumTargetType_Area: out.kind = StepTarget::Kind::Area; break;
    }
    if (out.kind != StepTarget::Kind::Area && from.HasDatumTargetParams()) {
        const auto at = from.GetDatumTargetAxis().Location();
        out.middle = kernel::Vec3{at.X(), at.Y(), at.Z()};
        out.length = from.GetDatumTargetLength();
        out.width = from.GetDatumTargetWidth();
    }
    return out;
}

void WriteTarget(const StepTarget& from, XCAFDimTolObjects_DatumObject& to) {
    to.IsDatumTarget(true);
    to.SetDatumTargetNumber(from.number);
    switch (from.kind) {
    case StepTarget::Kind::Point: to.SetDatumTargetType(XCAFDimTolObjects_DatumTargetType_Point); break;
    case StepTarget::Kind::Line: to.SetDatumTargetType(XCAFDimTolObjects_DatumTargetType_Line); break;
    case StepTarget::Kind::Rectangle: to.SetDatumTargetType(XCAFDimTolObjects_DatumTargetType_Rectangle); break;
    case StepTarget::Kind::Circle: to.SetDatumTargetType(XCAFDimTolObjects_DatumTargetType_Circle); break;
    case StepTarget::Kind::Area: to.SetDatumTargetType(XCAFDimTolObjects_DatumTargetType_Area); break;
    }
    if (from.middle) {
        const auto& away = from.away;
        to.SetDatumTargetAxis(gp_Ax2(gp_Pnt(from.middle->x, from.middle->y, from.middle->z), gp_Dir(away.x, away.y, away.z)));
        to.SetDatumTargetLength(from.length);
        to.SetDatumTargetWidth(from.width);
    }
}

std::vector<std::string> SizeSigns(const XCAFDimTolObjects_DimensionObject& from) {
    auto out = SignsOf(kSizes, from.GetModifiers());
    switch (from.GetQualifier()) {
    case XCAFDimTolObjects_DimensionQualifier_Min: out.emplace_back("MIN"); break;
    case XCAFDimTolObjects_DimensionQualifier_Max: out.emplace_back("MAX"); break;
    case XCAFDimTolObjects_DimensionQualifier_Avg: out.emplace_back("AVG"); break;
    case XCAFDimTolObjects_DimensionQualifier_None: break;
    }
    return out;
}

void WriteSigns(const StepTolerance& from, XCAFDimTolObjects_GeomToleranceObject& to) {
    for (const auto& sign : from.signs) {
        if (const auto known = Find(kTolerances, sign); known != kTolerances.end()) {
            to.AddModifier(known->second);
        }
    }
    if (from.sphere) {
        to.SetTypeOfValue(XCAFDimTolObjects_GeomToleranceTypeValue_SphericalDiameter);
    }
}

void WriteSigns(const StepDatum& from, XCAFDimTolObjects_DatumObject& to) {
    for (const auto& sign : from.signs) {
        if (const auto known = Find(kDatums, sign); known != kDatums.end()) {
            to.AddModifier(known->second);
        }
    }
}

namespace {

/// The signs of a common datum as numbers. One with a value of its own is never the same as another.
std::set<int> SignNumbers(const handle<StepDimTol_DatumReferenceElement>& datum) {
    std::set<int> out;
    const auto signs = datum.IsNull() ? nullptr : datum->Modifiers();
    for (int i = signs.IsNull() ? 1 : signs->Lower(); !signs.IsNull() && i <= signs->Upper(); ++i) {
        const auto simple = signs->Value(i).SimpleDatumReferenceModifierMember();
        out.insert(simple.IsNull() ? -i : static_cast<int>(simple->Value()));
    }
    return out;
}

/// Open CASCADE reads the signs of a datum also for the common datums after it, so "A(M)-B" becomes "A(M)-B(M)".
bool HasMixedDatums(const handle<Standard_Transient>& entity) {
    const auto place = handle<StepDimTol_DatumReferenceCompartment>::DownCast(entity);
    const auto together = place.IsNull() ? nullptr : place->Base().CommonDatumList();
    if (together.IsNull() || together->IsEmpty()) {
        return false;
    }
    const auto first = SignNumbers(together->First());
    return std::any_of(together->begin(), together->end(), [&](const auto& datum) { return SignNumbers(datum) != first; });
}

} // namespace

InFile CountInFile(const handle<Interface_InterfaceModel>& file) {
    InFile out;
    for (int i = 1; !file.IsNull() && i <= file->NbEntities(); ++i) {
        const auto& entity = file->Value(i);
        if (entity->IsKind(STANDARD_TYPE(StepDimTol_GeometricTolerance)) || IsUnreadTolerance(entity)) {
            ++out.tolerances;
        } else if (entity->IsKind(STANDARD_TYPE(StepDimTol_DatumTarget))) {
            ++out.targets;
        }
        if (entity->IsKind(STANDARD_TYPE(StepDimTol_NonUniformZoneDefinition)) || HasMixedDatums(entity)) {
            ++out.partly;
        }
    }
    return out;
}

} // namespace spark3d::io
