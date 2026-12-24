#include "spark3d/document/imported_body.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"

#include <algorithm>
#include <charconv>
#include <memory>
#include <string_view>
#include <system_error>
#include <utility>

namespace spark3d::document {

int NumberOfFeature(std::string_view id) {
    constexpr std::string_view kStart = "feat_";
    int number = 0;
    if (id.starts_with(kStart)) {
        const auto [end, error] = std::from_chars(id.data() + kStart.size(), id.data() + id.size(), number);
        return error == std::errc() && end == id.data() + id.size() ? number : 0;
    }
    return 0;
}

kernel::Result<FeatureNode> MakeImportedBody(const std::string& name, const kernel::Shape& shape) {
    auto brep = kernel::KernelAdapter::SerializeBrep(shape);
    if (!brep) {
        return kernel::Result<FeatureNode>::Failure(brep.error);
    }
    FeatureNode f;
    f.type = FeatureType::ImportedBody;
    f.name = name.empty() ? "Imported Part" : name;
    f.importedBrep = std::make_shared<const std::string>(std::move(brep.value));
    return kernel::Result<FeatureNode>::Success(std::move(f));
}

DocumentState DocumentOf(std::vector<FeatureNode> features) {
    DocumentState state;
    for (auto& f : features) {
        f.id = "feat_" + std::to_string(state.nextFeatureNum++);
        f.outputBodyId = "body_" + std::to_string(state.nextBodyNum++);
        state.features.push_back(std::move(f));
    }
    return state;
}

DocumentState DocumentWithSteps(std::vector<FeatureNode> features) {
    DocumentState state;
    state.nextBodyNum = static_cast<int>(BodiesMadeBy(features).size()) + 1;
    for (const auto& f : features) {
        state.nextFeatureNum = std::max(state.nextFeatureNum, NumberOfFeature(f.id) + 1);
    }
    state.features = std::move(features);
    return state;
}

std::vector<std::string> BodiesMadeBy(const std::vector<FeatureNode>& features) {
    std::vector<std::string> out;
    for (const auto& f : features) {
        if (!f.outputBodyId.empty() && std::find(out.begin(), out.end(), f.outputBodyId) == out.end()) {
            out.push_back(f.outputBodyId);
        }
    }
    return out;
}

} // namespace spark3d::document
