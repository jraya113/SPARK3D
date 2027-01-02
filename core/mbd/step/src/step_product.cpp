#include "spark3d/mbd/step_product.hpp"

#include "spark3d/document/project_properties.hpp"
#include "spark3d/mbd/product_data.hpp"

#include <algorithm>

namespace spark3d::mbd {

void AddProductToFile(const document::ICommandSession& session, const AnnotationSet& set, const std::vector<std::string>& bodies, io::AssemblyDocument& file) {
    for (std::size_t i = 0; i < file.roots.size() && i < bodies.size(); ++i) {
        const auto data = ProductDataOf(session, set, bodies[i]);
        for (const auto& [name, text] : data) {
            if (name != kGeneralToleranceName) { // AddToFile writes it.
                file.roots[i].pmi.push_back({name, text});
            }
        }
        if (file.roots.size() == 1) {
            const auto title = TextOf(data, "Title");
            file.product = {TextOf(data, "Part Number"), TextOf(data, "Revision"), title.empty() ? TextOf(data, "Description") : title};
        }
    }
}

bool HasDefinition(const io::AssemblyDocument& file) {
    const auto& product = file.product;
    return !file.annotations.empty() || !file.views.empty() || !product.number.empty() || !product.revision.empty() || !product.description.empty() ||
           (file.roots.size() == 1 && !file.roots.front().pmi.empty());
}

bool TakeProductFromFile(const io::AssemblyDocument& file, document::ICommandSession& session, AnnotationSet& set) {
    if (file.roots.size() != 1) {
        return false;
    }
    const auto& pmi = file.roots.front().pmi;
    const auto text = [&pmi](std::string_view name) {
        const auto found = std::find_if(pmi.begin(), pmi.end(), [&](const auto& one) { return one.name == name; });
        return found == pmi.end() ? std::string() : found->text;
    };
    const auto first = [](std::string one, const std::string& other) { return one.empty() ? other : one; };
    bool changed = false;
    if (auto own = document::ParseProjectProperties(session.Record(document::kProjectRecord)); own == document::ProjectProperties{}) {
        own.partNumber = first(text("Part Number"), file.product.number);
        own.revision = first(text("Revision"), file.product.revision);
        own.title = text("Title");
        own.description = text("Description");
        if (own.title.empty() && own.description.empty()) {
            own.description = file.product.description;
        }
        own.stockNumber = text("Stock Number");
        own.status = text("Status");
        own.project = text("Project");
        own.company = text("Company");
        changed = own != document::ProjectProperties{} && document::StoreProjectProperties(session, own).ok;
    }
    if (const auto notes = text(kNotesName); set.notes.empty() && !notes.empty()) {
        set.notes = notes;
        changed = true;
    }
    return changed;
}

} // namespace spark3d::mbd
