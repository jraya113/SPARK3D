#include "part_looks.hpp"

#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <NCollection_Sequence.hxx>
#include <Quantity_Color.hxx>
#include <Quantity_ColorRGBA.hxx>
#include <STEPConstruct_UnitContext.hxx>
#include <StepBasic_ConversionBasedUnit.hxx>
#include <StepBasic_ConversionBasedUnitAndMassUnit.hxx>
#include <StepBasic_DerivedUnit.hxx>
#include <StepBasic_DerivedUnitElement.hxx>
#include <StepBasic_MassUnit.hxx>
#include <StepBasic_MeasureWithUnit.hxx>
#include <StepBasic_NamedUnit.hxx>
#include <StepBasic_Product.hxx>
#include <StepBasic_ProductDefinition.hxx>
#include <StepBasic_ProductDefinitionFormation.hxx>
#include <StepBasic_SiUnit.hxx>
#include <StepBasic_SiUnitAndMassUnit.hxx>
#include <StepRepr_DescriptiveRepresentationItem.hxx>
#include <StepRepr_MeasureRepresentationItem.hxx>
#include <StepRepr_PropertyDefinition.hxx>
#include <StepRepr_PropertyDefinitionRepresentation.hxx>
#include <StepRepr_Representation.hxx>
#include <StepRepr_RepresentedDefinition.hxx>
#include <TCollection_AsciiString.hxx>
#include <TCollection_HAsciiString.hxx>
#include <TDataStd_Name.hxx>
#include <TDataStd_TreeNode.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS_Shape.hxx>
#include <XCAFDoc.hxx>
#include <XCAFDoc_ColorTool.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_MaterialTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <unordered_map>
#include <vector>

namespace spark3d::io {

namespace {

using Text = TCollection_HAsciiString;
constexpr double kGramsPerCubicCentimeter = 1000.0; // In kg/m3, as XCAF documents have densities in g/cm3
constexpr std::array kTypes{XCAFDoc_ColorSurf, XCAFDoc_ColorGen};

std::optional<ColorRGBA> ColorOf(const TDF_Label& label) {
    for (const auto type : kTypes) {
        if (Quantity_ColorRGBA color; XCAFDoc_ColorTool::GetColor(label, type, color)) {
            ColorRGBA out;
            color.GetRGB().Values(out.r, out.g, out.b, Quantity_TOC_sRGB);
            out.a = color.Alpha();
            return out;
        }
    }
    return std::nullopt;
}

std::string TextOf(const opencascade::handle<Text>& text) {
    if (text.IsNull()) {
        return {};
    }
    const std::string out = text->ToCString();
    const auto first = out.find_first_not_of(' ');
    return first == std::string::npos ? std::string() : out.substr(first, out.find_last_not_of(' ') + 1 - first);
}

/// In kilograms or meters
double SizeOfUnit(const opencascade::handle<StepBasic_NamedUnit>& unit, int depth = 0) {
    if (const auto si = opencascade::handle<StepBasic_SiUnit>::DownCast(unit); !si.IsNull()) {
        const double prefix = si->HasPrefix() ? STEPConstruct_UnitContext::ConvertSiPrefix(si->Prefix()) : 1.0;
        return si->Name() == StepBasic_sunGram ? 0.001 * prefix : si->Name() == StepBasic_sunMetre ? prefix : 0.0;
    }
    const auto other = opencascade::handle<StepBasic_ConversionBasedUnit>::DownCast(unit); // Such as pounds and inches
    const auto factor = other.IsNull() ? nullptr : opencascade::handle<StepBasic_MeasureWithUnit>::DownCast(other->ConversionFactor());
    constexpr int kDeepest = 8;
    return factor.IsNull() || depth > kDeepest ? 0.0 : factor->ValueComponent() * SizeOfUnit(factor->UnitComponent().NamedUnit(), depth + 1);
}

bool IsMass(const opencascade::handle<StepBasic_NamedUnit>& unit) {
    return !unit.IsNull() && (unit->IsKind(STANDARD_TYPE(StepBasic_SiUnitAndMassUnit)) || unit->IsKind(STANDARD_TYPE(StepBasic_ConversionBasedUnitAndMassUnit)) ||
                              unit->IsKind(STANDARD_TYPE(StepBasic_MassUnit)));
}

/// In kg/m3. The exponents say nothing, because files of Open CASCADE have wrong ones.
double UnitOfDensity(const opencascade::handle<StepBasic_DerivedUnit>& unit) {
    double mass = 0.0;
    double length = 0.0;
    for (int i = 1; !unit.IsNull() && i <= unit->NbElements(); ++i) {
        const auto part = unit->ElementsValue(i)->Unit();
        (IsMass(part) ? mass : length) = SizeOfUnit(part);
    }
    return length > 0.0 ? mass / (length * length * length) : 0.0;
}

bool Same(const ColorRGBA& a, const ColorRGBA& b) {
    constexpr double kStep = 0.5 / 255.0;
    return std::abs(a.r - b.r) < kStep && std::abs(a.g - b.g) < kStep && std::abs(a.b - b.b) < kStep;
}

} // namespace

std::optional<ColorRGBA> ColorOfPart(const TDF_Label& part) {
    const auto whole = ColorOf(part);
    NCollection_Sequence<TDF_Label> pieces;
    XCAFDoc_ShapeTool::GetSubShapes(part, pieces);
    std::unordered_map<TopoDS_Shape, ColorRGBA, TopTools_ShapeMapHasher, TopTools_ShapeMapHasher> own;
    std::vector<TopoDS_Shape> groups; // Solids and shells with a color
    for (const auto& piece : pieces) {
        const auto color = ColorOf(piece);
        const auto shape = color ? XCAFDoc_ShapeTool::GetShape(piece) : TopoDS_Shape();
        if (shape.IsNull() || shape.ShapeType() > TopAbs_FACE) {
            continue;
        }
        own.emplace(shape, *color);
        if (shape.ShapeType() != TopAbs_FACE) {
            groups.push_back(shape);
        }
    }
    if (own.empty()) {
        return whole;
    }
    // The smallest group last, so that the faces keep its color.
    std::sort(groups.begin(), groups.end(), [](const auto& a, const auto& b) { return a.ShapeType() < b.ShapeType(); });
    std::unordered_map<TopoDS_Shape, ColorRGBA, TopTools_ShapeMapHasher, TopTools_ShapeMapHasher> ofGroup;
    for (const auto& group : groups) {
        for (TopExp_Explorer face(group, TopAbs_FACE); face.More(); face.Next()) {
            ofGroup.insert_or_assign(face.Current(), own.at(group));
        }
    }
    struct Share {
        std::optional<ColorRGBA> color;
        double area = 0.0;
    };
    std::vector<Share> shares;
    for (TopExp_Explorer face(XCAFDoc_ShapeTool::GetShape(part), TopAbs_FACE); face.More(); face.Next()) {
        auto color = whole;
        if (const auto found = own.find(face.Current()); found != own.end()) {
            color = found->second;
        } else if (const auto inGroup = ofGroup.find(face.Current()); inGroup != ofGroup.end()) {
            color = inGroup->second;
        }
        GProp_GProps properties;
        BRepGProp::SurfaceProperties(face.Current(), properties);
        const auto same = std::find_if(shares.begin(), shares.end(), [&](const Share& share) {
            return share.color.has_value() == color.has_value() && (!color || Same(*share.color, *color));
        });
        auto& share = same == shares.end() ? shares.emplace_back(Share{color, 0.0}) : *same;
        share.area += std::abs(properties.Mass());
    }
    const auto most = std::max_element(shares.begin(), shares.end(), [](const Share& a, const Share& b) { return a.area < b.area; });
    return most == shares.end() ? whole : most->color;
}

void SetColorOfPart(const TDF_Label& part, const ColorRGBA& color) {
    const auto tool = XCAFDoc_DocumentTool::ColorTool(part);
    const Quantity_Color value(std::clamp(color.r, 0.0, 1.0), std::clamp(color.g, 0.0, 1.0), std::clamp(color.b, 0.0, 1.0), Quantity_TOC_sRGB);
    for (const auto type : kTypes) {
        tool->SetColor(part, value, type);
    }
}

WrittenMaterials ReadMaterials(const opencascade::handle<Interface_InterfaceModel>& file) {
    WrittenMaterials out;
    std::set<std::string> unclear;
    for (int i = 1; i <= file->NbEntities(); ++i) {
        const auto data = opencascade::handle<StepRepr_PropertyDefinitionRepresentation>::DownCast(file->Value(i));
        const auto property = data.IsNull() ? nullptr : data->Definition().PropertyDefinition();
        const auto held = data.IsNull() ? nullptr : data->UsedRepresentation();
        if (property.IsNull() || held.IsNull() || !TextOf(property->Name()).starts_with("material")) {
            continue;
        }
        const auto definition = opencascade::handle<StepBasic_ProductDefinition>::DownCast(property->Definition().Value());
        const auto formation = definition.IsNull() ? nullptr : definition->Formation();
        const auto product = formation.IsNull() || formation->OfProduct().IsNull() ? std::string() : TextOf(formation->OfProduct()->Name());
        for (int item = 1; item <= held->NbItems(); ++item) {
            const auto text = opencascade::handle<StepRepr_DescriptiveRepresentationItem>::DownCast(held->ItemsValue(item));
            const auto name = text.IsNull() ? std::string() : TextOf(text->Name());
            if (name.empty()) {
                continue;
            }
            out.names.insert(name);
            if (const auto [known, isNew] = out.ofProducts.emplace(product, name); !isNew && known->second != name) {
                unclear.insert(product);
            }
        }
    }
    for (const auto& product : unclear) {
        out.ofProducts.erase(product);
    }
    return out;
}

void ReadMaterialOfPart(const TDF_Label& part, const WrittenMaterials* written, AssemblyNode& node) {
    opencascade::handle<TDataStd_TreeNode> link;
    if (!part.FindAttribute(XCAFDoc::MaterialRefGUID(), link) || !link->HasFather()) {
        return;
    }
    opencascade::handle<Text> name;
    opencascade::handle<Text> description;
    opencascade::handle<Text> densityName;
    opencascade::handle<Text> densityType;
    double density = 0.0;
    if (!XCAFDoc_MaterialTool::GetMaterial(link->Father()->Label(), name, description, density, densityName, densityType)) {
        return;
    }
    node.material = TextOf(name);
    if (written && !written->names.contains(node.material)) {
        opencascade::handle<TDataStd_Name> product;
        const auto found = part.FindAttribute(TDataStd_Name::GetID(), product)
                               ? written->ofProducts.find(TCollection_AsciiString(product->Get()).ToCString())
                               : written->ofProducts.end();
        node.material = found == written->ofProducts.end() ? std::string() : found->second;
    }
}

std::map<std::string, double> ReadDensities(const opencascade::handle<Interface_InterfaceModel>& file) {
    struct Found {
        std::string name;
        double density = 0.0;
    };
    std::map<const Standard_Transient*, Found> ofProducts;
    for (int i = 1; i <= file->NbEntities(); ++i) {
        const auto data = opencascade::handle<StepRepr_PropertyDefinitionRepresentation>::DownCast(file->Value(i));
        const auto property = data.IsNull() ? nullptr : data->Definition().PropertyDefinition();
        const auto held = data.IsNull() ? nullptr : data->UsedRepresentation();
        if (property.IsNull() || held.IsNull() || TextOf(property->Name()) != "material property") {
            continue;
        }
        auto& found = ofProducts[property->Definition().Value().get()];
        for (int item = 1; item <= held->NbItems(); ++item) {
            const auto one = held->ItemsValue(item);
            if (const auto text = opencascade::handle<StepRepr_DescriptiveRepresentationItem>::DownCast(one); !text.IsNull()) {
                found.name = TextOf(text->Name());
            } else if (const auto number = opencascade::handle<StepRepr_MeasureRepresentationItem>::DownCast(one);
                       !number.IsNull() && TextOf(number->Name()).starts_with("density") && !number->Measure().IsNull()) {
                found.density = number->Measure()->ValueComponent() * UnitOfDensity(number->Measure()->UnitComponent().DerivedUnit());
            }
        }
    }
    std::map<std::string, double> out;
    std::set<std::string> unclear;
    for (const auto& [product, found] : ofProducts) {
        if (found.name.empty() || !std::isfinite(found.density) || found.density <= 0.0) {
            continue;
        }
        const auto [known, isNew] = out.emplace(found.name, found.density);
        if (!isNew && std::abs(known->second - found.density) > 1.0e-6 * found.density) {
            unclear.insert(found.name);
        }
    }
    for (const auto& name : unclear) {
        out.erase(name);
    }
    return out;
}

void CorrectWrittenDensities(const opencascade::handle<Interface_InterfaceModel>& file) {
    for (int i = 1; i <= file->NbEntities(); ++i) {
        const auto item = opencascade::handle<StepRepr_MeasureRepresentationItem>::DownCast(file->Value(i));
        const auto unit = item.IsNull() || item->Measure().IsNull() || !TextOf(item->Name()).starts_with("density")
                              ? opencascade::handle<StepBasic_DerivedUnit>()
                              : item->Measure()->UnitComponent().DerivedUnit();
        for (int part = 1; !unit.IsNull() && part <= unit->NbElements(); ++part) {
            const auto element = unit->ElementsValue(part);
            element->SetExponent(IsMass(element->Unit()) ? 1.0 : -3.0);
        }
    }
}

void SetMaterialOfPart(const TDF_Label& part, const AssemblyNode& node) {
    if (node.material.empty()) {
        return;
    }
    const opencascade::handle<Text> name = new Text(node.material.c_str());
    const opencascade::handle<Text> none = new Text("");
    XCAFDoc_DocumentTool::MaterialTool(part)->SetMaterial(part, name, none, node.density / kGramsPerCubicCentimeter, new Text("density measure"),
                                                          new Text("POSITIVE_RATIO_MEASURE"));
}

} // namespace spark3d::io
