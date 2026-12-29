// What a changed copy of a document would add to it, which is the preview of a plugin.
#include "spark3d/document/document_changes.hpp"
#include "spark3d/document/document_session.hpp"

#include <gtest/gtest.h>

namespace {

using namespace spark3d::document;

std::string AddBox(ICommandSession& session, double x) {
    FeatureNode box;
    box.type = FeatureType::Box;
    box.origin.x = x;
    box.parameters = {{"dx", 10}, {"dy", 10}, {"dz", 10}};
    const auto added = session.AddFeature(box);
    EXPECT_TRUE(added.ok) << added.error;
    return added.ok ? added.affectedBodyIds.front() : std::string();
}

TEST(DocumentChangesTest, OnlyWhatTheCopyChangedIsShown) {
    DocumentSession session;
    const auto same = AddBox(session, 0);
    const auto changed = AddBox(session, 20);
    const auto copy = session.Copy();
    EXPECT_TRUE(PreviewOfChanges(session, *copy).bodies.empty());

    std::string top;
    for (const auto& face : copy->ListFaces(changed)) {
        top = face.info.normal.z > 0.9 ? face.id : top;
    }
    ASSERT_TRUE(copy->PushPullFace(changed, top, 5).ok);
    const auto added = AddBox(*copy, 40);
    const auto preview = PreviewOfChanges(session, *copy);
    ASSERT_EQ(preview.bodies.size(), 2u);
    EXPECT_EQ(preview.bodies[0].id, changed);
    EXPECT_EQ(preview.bodies[1].id, added);
    EXPECT_TRUE(preview.removedBodyIds.empty());

    // The other way round, the new body is gone.
    EXPECT_EQ(PreviewOfChanges(*copy, session).removedBodyIds, std::vector<std::string>{added});
    EXPECT_NE(same, changed);
}

} // namespace
