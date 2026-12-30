#include "spark3d/bim/spark3d_addon_adapter.hpp"

#include <gtest/gtest.h>

using namespace spark3d::bim;

namespace {

class RecordingHost final : public IBimAddonHost {
public:
    std::string HostVersion() const override { return "0.7.5-test"; }
    void PostStatusMessage(const std::string& message) override { lastStatus = message; }
    void ApplySectionBox(const SectionBox3D& box) override { lastBox = box; }
    void HighlightElements(const std::vector<std::string>& ids) override { lastHighlighted = ids; }
    void FocusCameraOnBounds(const Aabb3& bounds) override { lastFocus = bounds; focused = true; }

    std::string lastStatus;
    SectionBox3D lastBox{};
    std::vector<std::string> lastHighlighted;
    Aabb3 lastFocus{};
    bool focused = false;
};

} // namespace

TEST(BimBridgeTest, AddonControllerDrivesHostSectionBoxAndClashFocus) {
    BimViewerSession session;
    RecordingHost host;
    BimAddonController ctrl(session, host);

    EXPECT_EQ(ctrl.Descriptor().apiVersion, kBimAddonApiVersion);

    SectionBox3D box;
    box.enabled = true;
    box.bounds = {{0, 0, 0}, {12, 12, 3.5}};
    ctrl.ApplySectionBox(box);
    EXPECT_TRUE(host.lastBox.enabled);
    EXPECT_NEAR(host.lastBox.bounds.max.z, 3.5, 1e-6);

    const int count = ctrl.FocusFirstClash();
    EXPECT_EQ(count, 1);
    EXPECT_TRUE(host.focused);
    ASSERT_EQ(host.lastHighlighted.size(), 2u);
    EXPECT_EQ(host.lastHighlighted[0], "BEAM_1");
    EXPECT_EQ(host.lastHighlighted[1], "DUCT_1");
}
