#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/presentation_file.hpp"
#include "spark3d/package/package.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>

namespace {

using namespace spark3d::document;

class PresentationFileTest : public ::testing::Test {
protected:
    PresentationFileTest()
        : folder(std::filesystem::temp_directory_path() /
                 ("spark3d_show_" + std::string(::testing::UnitTest::GetInstance()->current_test_info()->name()))) {
        std::filesystem::remove_all(folder);
        std::filesystem::create_directories(folder / "shows");
    }
    ~PresentationFileTest() override {
        std::error_code ignored;
        std::filesystem::remove_all(folder, ignored);
    }

    static PresentationFile Example(const std::string& model) {
        PresentationFile show;
        show.model = model;
        PresentationView view;
        view.name = "Apart";
        view.spacing = 150.0;
        view.moved["body_2"] = {1.0, -2.5, 3.0};
        view.trails = false;
        view.hidden = {"body_1"};
        view.camera = PresentationCamera{{1, 2, 3}, {4, 5, 6}, {0, 1, 0}, 42.0, 25.0, true};
        view.animation.actions = {{AnimationAction::Kind::ExplodeView, {}, 100.0, 0.0, 0.0, 4.0, true}};
        view.steps = {{"Base", {"body_1"}}, {"", {"body_2", "body_3"}}};
        show.views.Add({});
        show.shown = show.views.Add(view);
        show.properties["view"] = "text";
        return show;
    }

    void Write(const std::filesystem::path& path, const std::string& text) const {
        const spark3d::package::Entry entry{std::string(spark3d::package::kPresentationEntry), text};
        std::ofstream(path, std::ios::binary) << spark3d::package::Write({&entry, 1}).value();
    }

    std::filesystem::path folder;
};

TEST_F(PresentationFileTest, KeepsEverything) {
    const auto file = folder / "shows" / "show.spark3dshow";
    const auto show = Example(ComponentFileName(folder / "model.spark3d"));
    ASSERT_TRUE(SavePresentation(show, file));
    const auto read = LoadPresentation(file);
    ASSERT_TRUE(read) << read.error;
    EXPECT_EQ(read.value.model, show.model);
    EXPECT_EQ(read.value.shown, 2);
    EXPECT_EQ(read.value.properties, show.properties);
    EXPECT_EQ(SerializeViews(read.value.views), SerializeViews(show.views));
    const auto* view = read.value.views.Find(2);
    ASSERT_NE(view, nullptr);
    EXPECT_EQ(view->camera, show.views.Find(2)->camera);
    EXPECT_EQ(view->animation, show.views.Find(2)->animation);
    EXPECT_EQ(view->steps, show.views.Find(2)->steps);
    EXPECT_FALSE(view->trails);
    EXPECT_FALSE(read.value.views.Find(1)->camera);
    EXPECT_TRUE(read.value.views.Find(1)->steps.empty());
    EXPECT_EQ(SerializeViews({{*read.value.views.Find(1)}}).find("steps"), std::string::npos) << "Files without a manual stay as they were";
}

TEST_F(PresentationFileTest, FindsTheModelAfterBothMoved) {
    std::filesystem::create_directories(folder / "old");
    ASSERT_TRUE(SavePresentation(Example(ComponentFileName(folder / "old" / "model.spark3d")), folder / "old" / "show.spark3dshow"));
    std::filesystem::rename(folder / "old", folder / "new");
    const auto read = LoadPresentation(folder / "new" / "show.spark3dshow");
    ASSERT_TRUE(read) << read.error;
    EXPECT_EQ(read.value.model, ComponentFileName(folder / "new" / "model.spark3d"));
}

TEST_F(PresentationFileTest, LooksOnlyBesideItselfForAModelOnAnotherComputer) {
    const auto file = folder / "show.spark3dshow";
    Write(file, R"({"format":"SPARK3D presentation","version":1,"model":"//server/parts/model.spark3d","shown":1,"properties":{},)"
                R"("views":[{"id":1,"name":"One","spacing":0,"moved":{},"trails":true,"hidden":[]}]})");
    const auto read = LoadPresentation(file);
    ASSERT_TRUE(read) << read.error;
    EXPECT_EQ(read.value.model, ComponentFileName(folder / "model.spark3d"));
}

TEST_F(PresentationFileTest, RefusesOtherFiles) {
    EXPECT_FALSE(LoadPresentation(folder / "nothing.spark3dshow"));
    const auto file = folder / "bad.spark3dshow";
    std::ofstream(file) << "text";
    EXPECT_FALSE(LoadPresentation(file));
    ASSERT_TRUE(SaveDocument(DocumentSession().ExportState(), file));
    EXPECT_FALSE(LoadPresentation(file));
    Write(file, R"({"format":"SPARK3D presentation","version":99})");
    EXPECT_NE(LoadPresentation(file).error.find("newer"), std::string::npos);
    Write(file, R"({"format":"SPARK3D presentation","version":1,"model":"a","shown":1,"properties":{},"views":[]})");
    EXPECT_NE(LoadPresentation(file).error.find("damaged"), std::string::npos);
}

TEST_F(PresentationFileTest, ViewsHaveNamesAndNumbersOfTheirOwn) {
    PresentationViews views;
    PresentationView view;
    view.name = views.FreeName("View");
    EXPECT_EQ(views.Add(view), 1);
    EXPECT_EQ(views.FreeName("View"), "View 2");
    view.name = "View 2";
    EXPECT_EQ(views.Add(view), 2);
    EXPECT_EQ(views.FreeName("View"), "View 3");
    EXPECT_FALSE(ParseViews("[]"));
    EXPECT_FALSE(ParseViews("no"));
}

TEST_F(PresentationFileTest, OnlyTheRecordCanChange) {
    DocumentSession session;
    FeatureNode box;
    box.type = FeatureType::Box;
    box.parameters = {{"dx", 1}, {"dy", 1}, {"dz", 1}};
    ASSERT_TRUE(session.AddFeature(box).ok);
    ASSERT_TRUE(session.LoadState(session.ExportState()).ok);
    session.AllowOnlyRecord(kPresentationRecord);
    EXPECT_NE(session.AddFeature(box).error.find("Open that file"), std::string::npos);
    EXPECT_FALSE(session.SetRecord("other", "text").ok);
    EXPECT_FALSE(session.BeginFeatureEdit(session.ListFeatures().front().id).ok);
    EXPECT_FALSE(session.SetGlobalParameter("a", "1").ok);
    ASSERT_TRUE(session.SetRecord(kPresentationRecord, "views").ok);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(session.Record(kPresentationRecord), "");
    EXPECT_FALSE(session.CanUndo());

    // A copy, for example for an animation, can change, and so can the next document.
    EXPECT_TRUE(session.Copy()->AddFeature(box).ok);
    session.Reset();
    EXPECT_TRUE(session.AddFeature(box).ok);
}

} // namespace
