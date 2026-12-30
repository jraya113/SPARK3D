#include "spark3d/bim/ifcopenshell_bridge.hpp"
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

TEST(BimBridgeTest, ParsesWavefrontObjIntoIndexedTriangleScene) {
    const std::string obj = R"(
o CurvedWall
v 0 0 0
v 2 0 0
v 2 0 3
v 0 0 3
f 1 2 3 4
)";
    const auto res = IfcOpenShellBridge::ParseObjToScene(obj);
    ASSERT_TRUE(res.ok);
    ASSERT_EQ(res.value.nodes.size(), 1u);
    EXPECT_EQ(res.value.nodes[0].globalId, "CurvedWall");
    EXPECT_EQ(res.value.totalTriangles, 2u); // Quad triangulated cleanly into 2 tris
    EXPECT_NEAR(res.value.bounds.SizeX(), 2.0, 1e-6);
    EXPECT_NEAR(res.value.bounds.SizeZ(), 3.0, 1e-6);
}

TEST(BimBridgeTest, FindIfcConvertHandlesMissingExecutableSafely) {
    const auto missing = IfcOpenShellBridge::FindIfcConvert("C:/nonexistent_spark3d_bim_dir");
    // May or may not be on user PATH, but must never throw or crash.
    (void)missing;
    const auto failRes = IfcOpenShellBridge::LoadComplexIfcViaIfcConvert(
        "C:/nonexistent.ifc", "C:/nonexistent.obj", "C:/nonexistent_spark3d_bim_dir");
    EXPECT_FALSE(failRes.ok);
}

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
