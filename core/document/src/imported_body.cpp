#include "spark3d/document/imported_body.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"

#include <memory>
#include <utility>

namespace spark3d::document {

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

} // namespace spark3d::document
