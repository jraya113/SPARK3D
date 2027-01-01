#pragma once

#include "spark3d/bim/bim_types.hpp"

#include <string>
#include <vector>

namespace spark3d::bim {

/// Stable ABI contract allowing SPARK3D-BIM to develop 100% independently and
/// later mount into SPARK3D (Windows, Linux, and Android tablet) with one thin adapter.
inline constexpr const char* kBimAddonApiVersion = "spark3d.bim.addon/v1";

struct AddonDescriptor {
    std::string id = "org.spark3d.bim";
    std::string displayName = "Spark Designer BIM (Native IFC4)";
    std::string apiVersion = kBimAddonApiVersion;
    std::string addonVersion = "0.1.0";
    bool supportsWindows = true;
    bool supportsLinux = true;
    bool supportsAndroidTablet = true;
};

/// Minimal host interface implemented later by SPARK3D's shell/viewport/command layer.
class IBimAddonHost {
public:
    virtual ~IBimAddonHost() = default;

    [[nodiscard]] virtual std::string HostVersion() const = 0;
    virtual void PostStatusMessage(const std::string& message) = 0;
    virtual void ApplySectionBox(const SectionBox3D& box) = 0;
    virtual void HighlightElements(const std::vector<std::string>& globalIds) = 0;
    virtual void FocusCameraOnBounds(const Aabb3& bounds) = 0;
};

} // namespace spark3d::bim
