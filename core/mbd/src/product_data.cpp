#include "spark3d/mbd/product_data.hpp"

#include "spark3d/document/component.hpp"
#include "spark3d/document/project_properties.hpp"

#include <algorithm>
#include <array>

namespace spark3d::mbd {

namespace {

constexpr std::array<std::string_view, 8> kPassedOn{"Part Number", "Revision", "Title", "Description", "Stock Number", "Status", "Project", "Company"};

ProductData Chosen(const document::PropertyTexts& properties) {
    ProductData out;
    for (const auto name : kPassedOn) {
        if (auto text = document::TextOf(properties, name); !text.empty()) {
            out.emplace_back(name, std::move(text));
        }
    }
    return out;
}

} // namespace

const char* StandardText(drawing::DimensionStandard standard) {
    return standard == drawing::DimensionStandard::Asme ? "ASME Y14.5-2018" : "ISO 8015";
}

ProductData ProductDataOf(const document::ICommandSession& session, const AnnotationSet& set) {
    auto out = Chosen(document::PropertiesOf(session));
    const auto add = [&out](std::string_view name, std::string text) {
        if (!text.empty()) {
            out.emplace_back(name, std::move(text));
        }
    };
    if (!set.items.empty() || !set.notes.empty() || set.general != GeneralTolerance::None) {
        add(kStandardName, StandardText(set.standard));
    }
    if (set.general != GeneralTolerance::None) {
        add(kGeneralToleranceName, GeneralNote(set, PartFeatures(session).Unit()));
    }
    add(kNotesName, set.notes);
    return out;
}

ProductData ProductDataOf(const document::ICommandSession& session, const AnnotationSet& set, const std::string& body) {
    const auto features = session.ListFeatures();
    if (const auto placed = document::ComponentOfBody(features, body); placed.component && placed.component->component) {
        return Chosen(document::PropertiesOf(*placed.component->component));
    }
    return ProductDataOf(session, set);
}

std::string TextOf(const ProductData& data, std::string_view name) {
    const auto found = std::find_if(data.begin(), data.end(), [&](const auto& one) { return one.first == name; });
    return found == data.end() ? std::string() : found->second;
}

} // namespace spark3d::mbd
