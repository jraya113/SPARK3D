#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/presentation_file.hpp"
#include "spark3d/package/documents.hpp"
#include "spark3d/package/package.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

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

    /// The entry as it is in the file. Empty without one
    static std::string EntryIn(const std::filesystem::path& file, std::string_view name) {
        const auto reader = spark3d::package::OpenAt(file);
        return reader ? reader->Read(name).value_or(std::string()) : std::string();
    }

    static std::string BytesOf(const std::filesystem::path& file) {
        std::ifstream in(file, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), {}};
    }

    /// A presentation with instructions, media, and a value that SPARK3D does not know in every place that can have one
    void WriteInstructions(const std::filesystem::path& path) const {
        const std::vector<spark3d::package::Entry> entries{{std::string(spark3d::package::kPresentationEntry), kInstructions, 3},
                                                           {"media/seal.png", "a picture"},
                                                           {"media/unused.png", "nobody shows it"},
                                                           {"media/wrench.png", "a tool"},
                                                           {"notes/other.txt", "of another program"}};
        ASSERT_EQ(spark3d::package::SaveAt(path, spark3d::package::Kind::Presentation, entries), "");
    }

    static constexpr const char* kInstructions = R"({"format":"SPARK3D presentation","version":3,"model":"model.SPARK","shown":1,
        "properties":{"view":"text","level":7},"author":{"b":[1,null],"a":true},
        "views":[{"id":1,"name":"One","spacing":0,"moved":{},"trails":true,"hidden":[],"zone":1.5,
          "camera":{"position":[1,2,3],"focalPoint":[4,5,6],"viewUp":[0,1,0],"parallelScale":42,"viewAngle":25,"parallelProjection":true,"lens":"wide"},
          "steps":[
            {"id":"s1","title":"Base","bodies":["body_1"],"text":"Put it down.\nCheck it.","shapes":[{"body":"body_1"}],
             "fasteners":[{"name":"Screw","size":"M6 x 45","torque":"10 Nm","count":2,"grade":"8.8"}],
             "tools":[{"name":"Wrench","setting":"10 Nm","count":1,"picture":"wrench.png","shelf":4}],
             "notes":[{"kind":"warning","text":"Gloves","since":2},{"kind":"unheard","text":""}],
             "attachments":[{"kind":"picture","media":"seal.png","caption":"The seal","loop":false},
                            {"kind":"drawing","media":"gone.pdf","caption":"","page":3}]},
            {"id":"s2","title":"","bodies":["body_2","body_3"],"text":"Then these."},
            {"id":"s3","title":"Look","bodies":["body_1"],"notes":[{"kind":"check","text":"All tight"}]}]}]})";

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

TEST_F(PresentationFileTest, KeepsInstructionsMediaAndWhatItDoesNotKnow) {
    const auto first = folder / "first.SPARK";
    WriteInstructions(first);
    const auto read = LoadPresentation(first);
    ASSERT_TRUE(read) << read.error;
    const auto& step = read.value.views.views.at(0).steps.at(0);
    EXPECT_EQ(step.text, "Put it down.\nCheck it.");
    EXPECT_EQ(step.fasteners.at(0).count, 2);
    EXPECT_EQ(step.tools.at(0).picture, "wrench.png");
    EXPECT_EQ(step.notes.at(1).kind, "unheard");
    EXPECT_EQ(step.attachments.at(1).page, 3);
    EXPECT_EQ(step.others.at("shapes"), R"([{"body":"body_1"}])");

    // Every value is still there after a save, and nothing else.
    const auto saved = folder / "saved.SPARK";
    ASSERT_TRUE(SavePresentation(read.value, saved));
    using nlohmann::json;
    EXPECT_EQ(json::parse(EntryIn(saved, spark3d::package::kPresentationEntry)), json::parse(kInstructions));
    EXPECT_EQ(EntryIn(saved, "media/seal.png"), "a picture");
    EXPECT_EQ(EntryIn(saved, "media/wrench.png"), "a tool");
    EXPECT_EQ(EntryIn(saved, "notes/other.txt"), "of another program");
    const auto reader = spark3d::package::OpenAt(saved);
    EXPECT_FALSE(reader->Has("media/unused.png"));
    const auto* listed = reader->Listed();
    ASSERT_NE(listed, nullptr);
    EXPECT_EQ(listed->Find(spark3d::package::kPresentationEntry)->schemaVersion, 3);
    EXPECT_NE(ToText(*listed).find(R"("role": "media")"), std::string::npos);

    // Saved again without a change, over itself and after a way through the record, the file has the same bytes.
    const auto bytes = BytesOf(saved);
    auto again = LoadPresentation(saved);
    ASSERT_TRUE(again) << again.error;
    again.value.views = ParseViews(SerializeViews(again.value.views)).value;
    ASSERT_TRUE(SavePresentation(again.value, saved));
    EXPECT_TRUE(BytesOf(saved) == bytes);
}

TEST_F(PresentationFileTest, MediaStayInAFileWithOtherDocuments) {
    const auto file = folder / "Pump.SPARK";
    ASSERT_TRUE(SaveDocument(DocumentSession().ExportState(), file));
    const auto show = file / "presentations" / "Pump.SPARK";
    WriteInstructions(show);
    const auto read = LoadPresentation(show);
    ASSERT_TRUE(read) << read.error;
    ASSERT_TRUE(SavePresentation(read.value, show));
    EXPECT_EQ(EntryIn(show, "media/seal.png"), "a picture");
    EXPECT_FALSE(spark3d::package::OpenAt(show)->Has("media/unused.png"));
    EXPECT_NE(EntryIn(file, "document.json"), "");

    // Into a file of its own, without the model
    const auto alone = folder / "alone.SPARK";
    ASSERT_TRUE(SavePresentation(read.value, alone));
    EXPECT_EQ(EntryIn(alone, "media/seal.png"), "a picture");
    EXPECT_FALSE(spark3d::package::OpenAt(alone)->Has("document.json"));
}

TEST_F(PresentationFileTest, UnusedMediaComeBackWithTheirStep) {
    const auto file = folder / "show.SPARK";
    WriteInstructions(file);
    const auto read = LoadPresentation(file);
    ASSERT_TRUE(read) << read.error;
    std::vector<spark3d::package::PackedEntry> unused;
    auto shorter = read.value;
    shorter.views.views[0].steps.erase(shorter.views.views[0].steps.begin());
    ASSERT_TRUE(SavePresentation(shorter, file, &unused));
    EXPECT_FALSE(spark3d::package::OpenAt(file)->Has("media/seal.png"));
    EXPECT_EQ(unused.size(), 3U);
    ASSERT_TRUE(SavePresentation(read.value, file, &unused)); // After Undo
    EXPECT_EQ(EntryIn(file, "media/seal.png"), "a picture");
    EXPECT_EQ(EntryIn(file, "media/wrench.png"), "a tool");
    EXPECT_EQ(unused.size(), 1U);
}

TEST_F(PresentationFileTest, MediaNamedInUnknownValuesStay) {
    const auto file = folder / "show.SPARK";
    WriteInstructions(file);
    auto read = LoadPresentation(file);
    ASSERT_TRUE(read) << read.error;
    auto& others = read.value.views.views.at(0).steps.at(0).others;
    others["clips"] = R"([{"of":"see unused.png"}])";
    ASSERT_TRUE(SavePresentation(read.value, folder / "without.SPARK"));
    EXPECT_FALSE(spark3d::package::OpenAt(folder / "without.SPARK")->Has("media/unused.png"));
    others["clips"] = R"([{"of":"unused.png"}])";
    ASSERT_TRUE(SavePresentation(read.value, folder / "with.SPARK"));
    EXPECT_TRUE(spark3d::package::OpenAt(folder / "with.SPARK")->Has("media/unused.png"));
}

TEST_F(PresentationFileTest, JoinedStepsKeepTheUnknownValuesOfBoth) {
    PresentationStep first{"", {"a"}};
    first.others = {{"shapes", R"({"a":1,"both":1})"}, {"list", "[1]"}};
    PresentationStep second{"", {"b"}};
    second.others = {{"shapes", R"({"b":2,"both":2})"}, {"list", "[2]"}, {"new", "3"}};
    const auto joined = WithInstructions({first, second}, {{"", {"a", "b"}}});
    ASSERT_EQ(joined.size(), 1U);
    EXPECT_EQ(joined[0].others, (OtherValues{{"list", "[1]"}, {"new", "3"}, {"shapes", R"({"a":1,"b":2,"both":1})"}}));
}

TEST_F(PresentationFileTest, DoesNotSaveWhenTheMediaCannotBeRead) {
    const auto file = folder / "show.SPARK";
    WriteInstructions(file);
    const auto read = LoadPresentation(file);
    ASSERT_TRUE(read) << read.error;
    std::filesystem::resize_file(file, std::filesystem::file_size(file) / 2);
    const auto saved = SavePresentation(read.value, folder / "copy.SPARK");
    EXPECT_NE(saved.error.find("pictures"), std::string::npos) << saved.error;
}

TEST_F(PresentationFileTest, OnlyInstructionsRaiseTheVersion) {
    const auto file = folder / "show.SPARK";
    auto show = Example(ComponentFileName(folder / "model.SPARK"));
    const auto versionIn = [&]() {
        EXPECT_TRUE(SavePresentation(show, file));
        return nlohmann::json::parse(EntryIn(file, spark3d::package::kPresentationEntry)).at("version").get<int>();
    };
    EXPECT_EQ(versionIn(), 2);
    show.views.views[1].steps[0].others["shapes"] = "[1]";
    EXPECT_EQ(versionIn(), 3);
    show.views.views[1].steps[0].others.clear();
    show.views.views[1].steps[0].text = "Do it.";
    EXPECT_EQ(versionIn(), 3);
}

TEST_F(PresentationFileTest, RefusesInstructionsWithoutTheirKind) {
    const auto file = folder / "bad.SPARK";
    const std::string start = R"({"format":"SPARK3D presentation","version":3,"model":"a","shown":1,"properties":{},"views":[{"id":1,"name":"",)"
                              R"("spacing":0,"moved":{},"trails":true,"hidden":[],"steps":[{"title":"","bodies":[],)";
    for (const char* bad : {R"("notes":[{"text":"a"}])", R"("attachments":[{"kind":"picture"}])", R"("tools":{"name":"a"})", R"("fasteners":[1])",
                            R"("tools":[{"count":1e300}])"}) {
        Write(file, start + bad + "}]}]}");
        EXPECT_NE(LoadPresentation(file).error.find("damaged"), std::string::npos) << bad;
    }
    Write(file, start + R"("tools":[{}],"fasteners":[{}]}]}]})");
    const auto read = LoadPresentation(file);
    ASSERT_TRUE(read) << read.error;
    EXPECT_EQ(read.value.views.views[0].steps[0].tools.at(0).count, 1);
}

TEST_F(PresentationFileTest, InstructionsFollowTheBodiesOfTheirStep) {
    WriteInstructions(folder / "show.SPARK");
    const auto before = LoadPresentation(folder / "show.SPARK").value.views.views.at(0).steps;
    ASSERT_EQ(before.size(), 3U);
    const auto ids = [](const std::vector<PresentationStep>& steps) {
        std::string out;
        for (const auto& step : steps) {
            out += step.id + "(" + step.title + ") ";
        }
        return out;
    };
    // Nothing changed. The last step uses a body again, so that the manual shows it without bodies or not at all.
    EXPECT_EQ(WithInstructions(before, {{"Base", {"body_1"}}, {"", {"body_2", "body_3"}}}), before);
    // Moved, and with another title
    const auto moved = WithInstructions(before, {{"Now first", {"body_2", "body_3"}}, {"Base", {"body_1"}}});
    EXPECT_EQ(ids(moved), "s2(Now first) s1(Base) s3(Look) ");
    EXPECT_EQ(moved.at(1).others, before.at(0).others);
    // Taken apart: the first part has the instructions.
    const auto apart = WithInstructions(before, {{"", {"body_1"}}, {"", {"body_2"}}, {"", {"body_3"}}});
    EXPECT_EQ(ids(apart), "s1() s2() s3(Look) () ");
    // Joined
    const auto joined = WithInstructions(before, {{"All", {"body_1", "body_2", "body_3"}}});
    EXPECT_EQ(ids(joined), "s1(All) s3(Look) ");
    EXPECT_EQ(joined.at(0).text, "Put it down.\nCheck it.\nThen these.");
    // The model lost all of the bodies.
    EXPECT_EQ(WithInstructions(before, {}), before);
    // Steps without instructions are what the manual says.
    EXPECT_TRUE(WithInstructions({{"Old", {"gone"}}}, {}).empty());
}

} // namespace
