#include "step_callouts.hpp"

#include <Interface_UndefinedContent.hxx>
#include <StepAP242_ItemIdentifiedRepresentationUsage.hxx>
#include <StepAP242_ItemIdentifiedRepresentationUsageDefinition.hxx>
#include <StepData_UndefinedEntity.hxx>
#include <StepDimTol_Datum.hxx>
#include <StepDimTol_GeometricTolerance.hxx>
#include <StepRepr_DescriptiveRepresentationItem.hxx>
#include <StepRepr_PropertyDefinition.hxx>
#include <StepRepr_PropertyDefinitionRepresentation.hxx>
#include <StepRepr_Representation.hxx>
#include <StepRepr_RepresentedDefinition.hxx>
#include <StepRepr_ShapeAspect.hxx>
#include <StepRepr_ShapeAspectRelationship.hxx>
#include <StepShape_DimensionalLocation.hxx>
#include <StepShape_DimensionalSize.hxx>
#include <StepVisual_DraughtingCallout.hxx>
#include <TCollection_HAsciiString.hxx>

#include <array>
#include <cstring>
#include <string_view>
#include <utility>
#include <vector>

namespace spark3d::io {

namespace {

using opencascade::handle;

std::string TextOf(const handle<TCollection_HAsciiString>& text) {
    return text.IsNull() ? std::string() : std::string(text->ToCString());
}

/// CATIA writes signs as words, such as "#{diameter}85".
std::string WithSigns(const std::string& text) {
    constexpr std::array<std::pair<std::string_view, std::string_view>, 10> kSigns{{{"diameter", "\u2300"},
                                                                                   {"counterbore", "\u2334"},
                                                                                   {"countersink", "\u2335"},
                                                                                   {"depth", "\u21A7"},
                                                                                   {"conical-taper", "\u2332"},
                                                                                   {"slope", "\u2333"},
                                                                                   {"square", "\u25A1"},
                                                                                   {"degree", "\u00B0"},
                                                                                   {"plus-minus", "\u00B1"},
                                                                                   {"all-around", "\u232E"}}};
    std::string out;
    std::size_t from = 0;
    for (;;) {
        const auto open = text.find("#{", from);
        const auto close = open == std::string::npos ? open : text.find('}', open);
        if (close == std::string::npos) {
            return out + text.substr(from);
        }
        out += text.substr(from, open - from);
        const std::string_view word = std::string_view(text).substr(open + 2, close - open - 2);
        bool known = false;
        for (const auto& [name, sign] : kSigns) {
            if (name == word) {
                out += sign;
                known = true;
            }
        }
        out += known ? std::string() : text.substr(open, close + 1 - open);
        from = close + 1;
    }
}

struct Link {
    std::string picture;
    handle<Standard_Transient> thing;
};

} // namespace

std::map<std::string, Callout> ReadCallouts(const handle<Interface_InterfaceModel>& file) {
    std::map<std::string, Callout> out;
    if (file.IsNull()) {
        return out;
    }
    std::vector<Link> links;
    std::map<const Standard_Transient*, std::string> letters; // Of the things that are related to a datum
    std::map<const Standard_Transient*, std::string> texts;   // Of properties
    const auto link = [&links](const handle<Standard_Transient>& picture, const handle<Standard_Transient>& thing) {
        const auto callout = handle<StepVisual_DraughtingCallout>::DownCast(picture);
        if (!callout.IsNull() && !thing.IsNull()) {
            links.push_back({TextOf(callout->Name()), thing});
        }
    };
    for (int i = 1; i <= file->NbEntities(); ++i) {
        const auto& entity = file->Value(i);
        if (const auto usage = handle<StepAP242_ItemIdentifiedRepresentationUsage>::DownCast(entity); !usage.IsNull()) {
            for (int item = 1; item <= usage->NbIdentifiedItem(); ++item) {
                link(usage->IdentifiedItemValue(item), usage->Definition().Value());
            }
        } else if (const auto other = handle<StepData_UndefinedEntity>::DownCast(entity); !other.IsNull()) {
            // Open CASCADE does not know this kind, which came with the second edition of AP242.
            const auto content = other->UndefinedContent();
            constexpr int kDefinition = 3;
            constexpr int kPicture = 5;
            if (!other->IsComplex() && std::strcmp(other->StepType(), "DRAUGHTING_MODEL_ITEM_ASSOCIATION_WITH_PLACEHOLDER") == 0 &&
                !content.IsNull() && content->NbParams() >= kPicture && content->IsParamEntity(kDefinition) && content->IsParamEntity(kPicture)) {
                link(content->ParamEntity(kPicture), content->ParamEntity(kDefinition));
            }
        } else if (const auto relation = handle<StepRepr_ShapeAspectRelationship>::DownCast(entity); !relation.IsNull()) {
            const auto a = relation->RelatingShapeAspect();
            const auto b = relation->RelatedShapeAspect();
            for (const auto& [one, two] : {std::pair{a, b}, std::pair{b, a}}) {
                if (const auto datum = handle<StepDimTol_Datum>::DownCast(two); !datum.IsNull() && !one.IsNull()) {
                    letters[one.get()] = TextOf(datum->Identification());
                }
            }
        } else if (const auto data = handle<StepRepr_PropertyDefinitionRepresentation>::DownCast(entity); !data.IsNull()) {
            const auto property = data->Definition().PropertyDefinition();
            const auto held = data->UsedRepresentation();
            if (property.IsNull() || held.IsNull() || TextOf(property->Name()) != "semantic text") {
                continue;
            }
            std::string text;
            for (int item = 1; item <= held->NbItems(); ++item) {
                if (const auto line = handle<StepRepr_DescriptiveRepresentationItem>::DownCast(held->ItemsValue(item)); !line.IsNull()) {
                    text += (item > 1 ? "\n" : "") + WithSigns(TextOf(line->Description()));
                }
            }
            if (const auto last = text.find_last_not_of(" \n"); last != std::string::npos) {
                texts[property.get()] = text.substr(0, last + 1);
            }
        }
    }

    for (const auto& [name, thing] : links) {
        Callout one;
        if (const auto letter = letters.find(thing.get()); letter != letters.end()) {
            one = {Callout::Kind::Datum, letter->second};
        } else if (const auto text = texts.find(thing.get()); text != texts.end()) {
            one = {Callout::Kind::Text, text->second};
        } else if (thing->IsKind(STANDARD_TYPE(StepDimTol_GeometricTolerance))) {
            one.kind = Callout::Kind::Tolerance;
        } else if (thing->IsKind(STANDARD_TYPE(StepShape_DimensionalSize)) || thing->IsKind(STANDARD_TYPE(StepShape_DimensionalLocation))) {
            one.kind = Callout::Kind::Size;
        } else {
            continue; // Such as the faces that the picture points at
        }
        const auto [known, isNew] = out.emplace(name, one);
        if (isNew || (known->second.kind == one.kind && known->second.text == one.text)) {
            continue;
        }
        // The words of a size are linked in the same way as the size itself.
        if (known->second.kind == Callout::Kind::Text && one.kind != Callout::Kind::Text) {
            known->second = one;
        } else if (one.kind != Callout::Kind::Text) {
            known->second = {};
        } else if (known->second.kind == Callout::Kind::Text) {
            known->second = {};
        }
    }
    return out;
}

} // namespace spark3d::io
