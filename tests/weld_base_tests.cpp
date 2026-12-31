// The welded machine base of the manual, welded in one go.
#include "sketch_model_fixture.hpp"
#include "spark3d/assembly/clearance.hpp"
#include "spark3d/generators/profiles.hpp"
#include "weld_document_fixture.hpp"

namespace {

using namespace spark3d;
using namespace spark3d::document;

class WeldBaseTest : public tests::WeldDocumentTest {
protected:
    /// A square tube that stands on z, with its low corner here.
    std::string Leg(double x, double y, double z, double height) {
        const auto outside = Box({x, y, z}, {40, 40, height});
        const auto inside = Box({x + 3, y + 3, z}, {34, 34, height});
        FeatureNode cut;
        cut.type = FeatureType::CombineBodies;
        cut.targetBodyId = outside;
        cut.toolBodyIds = {inside};
        cut.booleanOp = kernel::BooleanOp::Cut;
        Add(cut);
        return outside;
    }
};

TEST_F(WeldBaseTest, IsWeldedInOneGo) {
    tests::Drawing lines;
    lines.Rect({-400, -250}, {400, 250});
    FeatureNode sketch;
    sketch.type = FeatureType::Sketch;
    sketch.sketch = std::make_shared<const SketchData>(lines.Data());
    sketch.parameters = {{param::kPlane, static_cast<double>(StandardPlane::XY)}};
    const auto drawn = Try(sketch);
    ASSERT_TRUE(drawn.ok) << drawn.error;
    FeatureNode frame;
    frame.type = FeatureType::Frame;
    frame.referenceFeatureIds = {drawn.affectedFeatureIds.front()};
    frame.parameters = {{param::kKind, static_cast<double>(generators::ProfileFamily::SquareTube)}, {param::kSize, 5.0}};
    const auto tubes = Try(frame);
    ASSERT_TRUE(tubes.ok) << tubes.error;
    ASSERT_EQ(session.ListBodies().size(), 4u);
    for (const double x : {-420.0, 380.0}) {
        for (const double y : {-270.0, 230.0}) {
            Leg(x, y, -600, 580); // Up to the underside of the tubes, flush with their outside
            Box({x - 30, y - 30, -610}, {100, 100, 10});
        }
    }
    const auto parts = Bodies();
    ASSERT_EQ(parts.size(), 12u);
    const auto welds = ProposeWelds(session, parts, {});
    ASSERT_TRUE(welds) << welds.error;
    std::map<std::string, int> joints; // Of each part
    std::vector<std::string> beads;
    for (const auto& weld : welds.value) {
        const auto made = Try(weld);
        EXPECT_TRUE(made.ok) << weld.targetBodyId << " and " << weld.toolBodyId << ": " << made.error;
        if (made.ok) {
            beads.push_back(made.affectedBodyIds.back());
            ++joints[weld.targetBodyId];
            ++joints[weld.toolBodyId];
        }
    }
    for (const auto& part : parts) {
        EXPECT_GE(joints[part], 1) << part << " is loose";
    }

    std::vector<assembly::CheckedPart> checked;
    for (const auto& body : session.ListBodies()) {
        checked.push_back({body.id, session.GetBodyShape(body.id).value});
    }
    auto report = assembly::CheckClearances(checked, {});
    EXPECT_GT(LeaveOutMeetingWelds(report, session), 0) << "the beads in the corners of the tubes";
    for (const auto& pair : report.pairs) {
        ADD_FAILURE() << pair.a << " and " << pair.b << " overlap by " << pair.volume << " mm3 " << pair.note;
    }
}

} // namespace
