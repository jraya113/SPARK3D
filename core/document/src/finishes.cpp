#include "spark3d/document/finishes.hpp"

#include "spark3d/document/feature_params.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace spark3d::document {

namespace {

struct FinishText {
    const char* name;
    int color;
};
constexpr std::array kFinishes{
    FinishText{"Paint", 0x2f6fb5}, FinishText{"Powder coating", 0x3a3f45}, FinishText{"Anodizing", 0x8fa3b8},
    FinishText{"Plating", 0xd9c27a}, FinishText{"Galvanizing", 0xb4bcc2}, FinishText{"Heat treatment", 0x6f5b7e},
    FinishText{"Polishing", 0xe4e8ec}, FinishText{"Blasting", 0x9a9a94}, FinishText{"Other finish", 0xc98a4b}};
static_assert(kFinishes.size() == static_cast<std::size_t>(FinishKind::Other) + 1);

const FinishText& TextOf(FinishKind kind) {
    const auto index = static_cast<std::size_t>(kind);
    return kFinishes[index < kFinishes.size() ? index : kFinishes.size() - 1];
}

/// True for the face itself and for the pieces that it was divided into.
bool IsPartOf(const FaceRef& face, const std::string& id) {
    return face.id == id || face.parentId == id || face.id.starts_with(id + ".");
}

} // namespace

const char* NameOfFinish(FinishKind kind) {
    return TextOf(kind).name;
}

int UsualColor(FinishKind kind) {
    return TextOf(kind).color;
}

std::vector<FinishedFaces> FinishesOf(const ICommandSession& session) {
    std::vector<FinishedFaces> all;
    for (const auto& f : session.ListFeatures()) {
        if (f.type != FeatureType::Finish || !IsActive(f)) {
            continue;
        }
        const auto value = [&](const char* name, double fallback) {
            const auto it = f.parameters.find(name);
            return it == f.parameters.end() ? fallback : it->second;
        };
        FinishedFaces found;
        found.featureId = f.id;
        found.name = f.name;
        found.text = f.text;
        found.kind = static_cast<FinishKind>(std::lround(value(param::kKind, 0.0)));
        found.thickness = value(param::kThickness, 0.0);
        found.color = static_cast<int>(std::lround(value(param::kColor, UsualColor(found.kind))));
        found.bodyId = f.targetBodyId;
        for (const auto& face : session.ListFaces(f.targetBodyId)) {
            const bool isHis = f.targetFaceIds.empty() || std::any_of(f.targetFaceIds.begin(), f.targetFaceIds.end(),
                                                                      [&](const auto& id) { return IsPartOf(face, id); });
            if (isHis) {
                found.faces.push_back(face.currentIndex);
                found.area += face.info.area;
            }
        }
        all.push_back(std::move(found));
    }
    return all;
}

} // namespace spark3d::document
