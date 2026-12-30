#pragma once

#include "spark3d/bim/addon_interface.hpp"
#include "spark3d/bim/scene_model.hpp"

#include <string>
#include <vector>

namespace spark3d::bim {

/// Reference controller gluing `BimViewerSession` to any host implementing `IBimAddonHost`.
/// When SPARK3D-BIM is later mounted into SPARK3D, SPARK3D only implements `IBimAddonHost`
/// once — zero edits needed inside `core/bim`.
class BimAddonController {
public:
    BimAddonController(BimViewerSession& session, IBimAddonHost& host) noexcept
        : session_(session), host_(host) {}

    [[nodiscard]] AddonDescriptor Descriptor() const { return {}; }

    void ApplySectionBox(const SectionBox3D& box) {
        session_.SetSectionBox(box);
        host_.ApplySectionBox(box);
        host_.PostStatusMessage(box.enabled ? "BIM Section Box enabled."
                                            : "BIM Section Box disabled.");
    }

    int FocusFirstClash() {
        const auto clashes = session_.Document().DetectClashes(true, 0.0);
        if (clashes.empty()) {
            host_.HighlightElements({});
            host_.PostStatusMessage("BIM Clash Check: 0 clashes detected.");
            return 0;
        }
        const auto& c = clashes.front();
        host_.HighlightElements({c.elementAGlobalId, c.elementBGlobalId});
        const auto a = session_.Document().FindElement(c.elementAGlobalId);
        const auto b = session_.Document().FindElement(c.elementBGlobalId);
        if (a && b) {
            Aabb3 combined{
                {std::min(a->bounds.min.x, b->bounds.min.x),
                 std::min(a->bounds.min.y, b->bounds.min.y),
                 std::min(a->bounds.min.z, b->bounds.min.z)},
                {std::max(a->bounds.max.x, b->bounds.max.x),
                 std::max(a->bounds.max.y, b->bounds.max.y),
                 std::max(a->bounds.max.z, b->bounds.max.z)},
            };
            host_.FocusCameraOnBounds(combined);
        }
        host_.PostStatusMessage("Focused clash " + c.id + ": " + c.description);
        return static_cast<int>(clashes.size());
    }

private:
    BimViewerSession& session_;
    IBimAddonHost& host_;
};

} // namespace spark3d::bim
