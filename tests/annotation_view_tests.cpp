// Design views that show some of the annotations.
#include "spark3d/document/document_session.hpp"
#include "spark3d/mbd/annotation_views.hpp"

#include <gtest/gtest.h>

#include <string>

namespace {

using namespace spark3d;
using kernel::Vec3;

mbd::Annotation NoteIn(int id, Vec3 right, Vec3 up) {
    mbd::Annotation out;
    out.id = id;
    out.frame = {right, up};
    out.content = mbd::Note{"Note " + std::to_string(id)};
    return out;
}

/// 1 faces the front, 2 the top, and 3 the back.
mbd::AnnotationSet ThreeNotes() {
    mbd::AnnotationSet set;
    set.items = {NoteIn(1, {1, 0, 0}, {0, 0, 1}), NoteIn(2, {1, 0, 0}, {0, 1, 0}), NoteIn(3, {-1, 0, 0}, {0, 0, 1})};
    set.nextId = 4;
    return set;
}

TEST(AnnotationViews, EachViewShowsItsOwn) {
    const auto set = ThreeNotes();
    EXPECT_EQ(mbd::ShownIn(set, nullptr), (std::set<int>{1, 2, 3}));
    document::DesignView view;
    EXPECT_EQ(mbd::ShownIn(set, &view), (std::set<int>{1, 2, 3})) << "Views of older files show all";
    view.annotations = std::set<int>{2};
    EXPECT_EQ(mbd::ShownIn(set, &view), (std::set<int>{2}));
    const auto inView = mbd::InView(set, &view);
    EXPECT_TRUE(inView.items[0].hidden);
    EXPECT_FALSE(inView.items[1].hidden);
    auto weld = set.items[0];
    weld.weld = "weld_1";
    EXPECT_TRUE(mbd::IsInView(weld, &view));
}

TEST(AnnotationViews, OnlyWhatFacesTheViewerCanBeRead) {
    const auto set = ThreeNotes();
    EXPECT_EQ(mbd::Readable(set, {{0, -1, 0}, {0, 0, 1}}), (std::set<int>{1}));
    EXPECT_EQ(mbd::Readable(set, {{0, 0, 1}, {0, 1, 0}}), (std::set<int>{2}));
    EXPECT_EQ(mbd::Readable(set, {{1, -1, 1}, {0, 0, 1}}), (std::set<int>{1, 2})) << "From a corner";
}

TEST(AnnotationViews, NewAnnotationsBelongToTheViewThatIsShown) {
    document::DocumentSession session;
    auto set = ThreeNotes();
    ASSERT_TRUE(mbd::StoreInActiveView(session, set).ok);

    document::Representations all;
    const int id = document::AddView(all, "Front");
    all.FindView(id)->annotations = std::set<int>{1};
    all.FindView(id)->section = document::ViewSection{document::ViewSection::Kind::Quarter, {{1, 2, 3}, {0, 0, 1}, {1, 0, 0}}, kernel::Plane3{{4, 5, 6}, {0, 1, 0}, {1, 0, 0}}};
    ASSERT_TRUE(document::StoreRepresentations(session, all).ok);

    set.items.push_back(NoteIn(4, {1, 0, 0}, {0, 0, 1}));
    set.nextId = 5;
    ASSERT_TRUE(mbd::StoreInActiveView(session, set).ok);
    auto read = document::ReadRepresentations(session);
    EXPECT_EQ(read.ActiveView()->annotations, (std::set<int>{1, 4}));
    EXPECT_EQ(read.ActiveView()->section, all.ActiveView()->section);
    ASSERT_TRUE(session.Undo().ok); // One step for both records
    EXPECT_EQ(document::ReadRepresentations(session).ActiveView()->annotations, (std::set<int>{1}));
    EXPECT_EQ(mbd::Parse(session.Record(mbd::kAnnotationsRecord)).value.items.size(), 3U);

    EXPECT_TRUE(mbd::SetInActiveView(read, set, 1, false));
    EXPECT_EQ(read.ActiveView()->annotations, (std::set<int>{4}));
    read.FindView(id)->isLocked = true;
    EXPECT_FALSE(mbd::SetInActiveView(read, set, 1, true));
    read.activeView = 0;
    EXPECT_FALSE(mbd::SetInActiveView(read, set, 1, true)) << "The default view shows all";
}

} // namespace
