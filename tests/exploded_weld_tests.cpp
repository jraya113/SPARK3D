// An exploded view shows the parts without the welds between them.
#include "spark3d/viewport/exploded_view.hpp"
#include "spark3d/viewport/model_scene.hpp"
#include "weld_document_fixture.hpp"

#include <vtkActor.h>
#include <vtkGenericOpenGLRenderWindow.h>
#include <vtkNew.h>
#include <vtkRenderer.h>

#include <algorithm>

namespace {

using namespace spark3d;
using viewport::BodyShift;
using viewport::ExplodedShifts;

class ExplodedWeldTest : public tests::WeldDocumentTest {
protected:
    ExplodedWeldTest() {
        window_->SetSize(400, 300);
        window_->AddRenderer(renderer_);
        plate_ = Box({0, 0, 0}, {200, 200, 10});
    }

    void AddPost() {
        post_ = Box({60, 60, 10}, {50, 50, 80});
        weld_ = Add(Weld(document::WeldKind::Fillet, post_, {1, 0, 0}, plate_, {0, 0, 1}, {{document::param::kLeg, 5.0}}));
        scene_.Sync(viewport::CaptureBodies(session));
        scene_.SetAnnotations(viewport::CaptureAnnotations(session));
    }

    static const BodyShift& Of(const std::vector<BodyShift>& shifts, const std::string& body) {
        const auto it = std::find_if(shifts.begin(), shifts.end(), [&](const auto& shift) { return shift.bodyId == body; });
        EXPECT_NE(it, shifts.end()) << body;
        return *it;
    }

    /// How many things are drawn apart from the bodies.
    int OthersShown() {
        int count = 0;
        auto* actors = renderer_->GetActors();
        actors->InitTraversal();
        while (auto* actor = actors->GetNextActor()) {
            count += actor->GetVisibility();
        }
        return count;
    }

    vtkNew<vtkGenericOpenGLRenderWindow> window_;
    vtkNew<vtkRenderer> renderer_;
    viewport::ModelScene scene_{renderer_};
    std::string plate_;
    std::string post_;
    std::string weld_;
};

TEST_F(ExplodedWeldTest, TheWeldIsHiddenWhileThePartsAreApart) {
    AddPost();
    ASSERT_TRUE(scene_.BodyActor(weld_)->GetVisibility());
    const auto shifts = ExplodedShifts(session, 100.0);
    EXPECT_TRUE(Of(shifts, weld_).hidden);
    EXPECT_FALSE(Of(shifts, post_).hidden);
    EXPECT_GT(Of(shifts, post_).motion.origin.z, 1.0);

    scene_.SetExplodedView(shifts);
    EXPECT_FALSE(scene_.BodyActor(weld_)->GetVisibility());
    EXPECT_TRUE(scene_.BodyActor(post_)->GetVisibility());
    EXPECT_TRUE(scene_.HiddenBodies().empty()) << "Nobody has hidden it by hand";
    scene_.Sync(viewport::CaptureBodies(session));
    EXPECT_FALSE(scene_.BodyActor(weld_)->GetVisibility());
    scene_.SetHiddenBodies({});
    EXPECT_FALSE(scene_.BodyActor(weld_)->GetVisibility());

    scene_.SetExplodedView({});
    EXPECT_TRUE(scene_.BodyActor(weld_)->GetVisibility());
}

TEST_F(ExplodedWeldTest, ItsSymbolIsHiddenToo) {
    AddPost();
    auto shifts = ExplodedShifts(session, 100.0);
    for (auto& shift : shifts) {
        shift.hidden = false; // Only the symbol makes the difference here.
    }
    const int before = OthersShown();
    scene_.SetExplodedView(shifts, false);
    EXPECT_LT(OthersShown(), before);
    scene_.SetExplodedView({});
    EXPECT_EQ(OthersShown(), before);
}

TEST_F(ExplodedWeldTest, TheWeldStaysWhileThePartsAreTogether) {
    AddPost();
    const auto together = ExplodedShifts(session, 0.0);
    EXPECT_FALSE(Of(together, weld_).hidden);
    EXPECT_FALSE(Of(together, post_).exploded);
    // Moved by hand alone
    const auto shifts = ExplodedShifts(session, 0.0, {{post_, {0, 0, 40}}});
    EXPECT_TRUE(Of(shifts, weld_).hidden);
    EXPECT_DOUBLE_EQ(Of(shifts, post_).motion.origin.z, 40.0);
}

TEST_F(ExplodedWeldTest, WeldsDoNotCountAsParts) {
    EXPECT_FALSE(viewport::HasPartsToExplode(session));
    AddPost();
    EXPECT_TRUE(viewport::HasPartsToExplode(session));
    const auto before = Of(ExplodedShifts(session, 100.0), post_).motion.origin.z;
    session.Undo();
    EXPECT_NEAR(Of(ExplodedShifts(session, 100.0), post_).motion.origin.z, before, 1.0e-9);
}

} // namespace
