#pragma once

#include "scene_state.hpp"
#include "spark3d/viewport/model_scene.hpp"

#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace spark3d::viewport {

/// The colors, materials and pictures of the bodies.
class BodyLooks {
public:
    /// `scene` must outlive it.
    explicit BodyLooks(const SceneState& scene) : scene_(scene) {}

    void Set(const std::vector<BodyLook>& looks);
    /// For bodies without a look of their own. Null for the plain appearance.
    void SetAppearance(const PbrMaterialSpec* preset) { appearance_ = preset; }
    /// See ModelScene::SetFinishLight. False when nothing changes.
    bool SetFinishLight(LightingPreset preset);

    /// Gives a body its look.
    void Apply(const std::string& id, BodyRenderEntry& entry);
    /// Gives faces the colors that the look of the body has for them.
    void PaintFaces(const std::string& id, BodyRenderEntry& entry);
    /// They are there when the faces have their own look.
    void ShowDecals(const std::string& id, const BodyRenderEntry& entry) const;
    /// Makes a body see-through whose look asks for it.
    void Fade(const std::string& id, BodyRenderEntry& entry) const;

private:
    void ApplyLook(const std::string& id, BodyRenderEntry& entry);
    /// Lays the pictures of the body onto its faces.
    void DrawDecals(const std::string& id, BodyRenderEntry& entry);

    const SceneState& scene_;
    std::unordered_map<std::string, BodyLook> looks_;
    const PbrMaterialSpec* appearance_ = nullptr;
    std::optional<LightingPreset> finishLight_;
};

} // namespace spark3d::viewport
