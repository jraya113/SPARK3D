// What the model browser adds to a document, and what a document says about itself
#include "sketch_model_fixture.hpp"
#include "spark3d/document/browser_notes.hpp"
#include "spark3d/document/project_properties.hpp"
#include "spark3d/mbd/sketch_sizes.hpp"
#include "spark3d/package/property_texts.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>

namespace {

using namespace spark3d::document;
using spark3d::mbd::SketchSizes;
using spark3d::tests::Drawing;

class BrowserNotesTest : public spark3d::tests::SketchModelTest {
protected:
    [[nodiscard]] BrowserNotes Notes() const { return ReadBrowserNotes(session); }
};

TEST_F(BrowserNotesTest, BodiesHaveANameThatCanBeChanged) {
    const auto body = Box(10, 10, 10);
    EXPECT_EQ(BodyName({}, "body_7"), "Solid7");
    EXPECT_EQ(BodyName({}, "something else"), "something else");
    auto notes = Notes();
    notes.bodyNames[body] = "Lid";
    notes.bodyColors[body] = {1.0, 0.5, 0.0};
    ASSERT_TRUE(StoreBrowserNotes(session, notes).ok);
    EXPECT_EQ(BodyName(Notes(), body), "Lid");

    DocumentSession other;
    ASSERT_TRUE(other.LoadState(session.ExportState()).ok);
    EXPECT_EQ(ReadBrowserNotes(other), notes);
    EXPECT_EQ(session.Record(kBrowserRecord), BrowserRecord(notes));
    EXPECT_TRUE(BrowserRecord({}).empty());
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(Notes(), BrowserNotes{});
}

TEST_F(BrowserNotesTest, ABodyThatIsAwayKeepsItsName) {
    const auto body = Box(10, 10, 10);
    const auto second = Box(10, 10, 10, {50, 0, 0});
    auto notes = Notes();
    notes.bodyNames = {{body, "Lid"}};
    ASSERT_TRUE(StoreBrowserNotes(session, notes).ok);
    auto feature = session.ListFeatures().front();
    ASSERT_TRUE(session.SetSuppressed(feature.id, true).ok);
    EXPECT_TRUE(Notes().bodyNames.empty());
    notes = Notes();
    notes.bodyNames[second] = "Base"; // Something else changes meanwhile.
    ASSERT_TRUE(StoreBrowserNotes(session, notes).ok);
    ASSERT_TRUE(session.SetSuppressed(feature.id, false).ok);
    EXPECT_EQ(Notes().bodyNames, (std::map<std::string, std::string>{{body, "Lid"}, {second, "Base"}}));
}

TEST_F(BrowserNotesTest, AFeatureIsInOneFolderAtATime) {
    Box(1, 1, 1);
    Box(1, 1, 1, {5, 0, 0});
    const auto features = session.ListFeatures();
    const std::string a = features[0].id;
    const std::string b = features[1].id;
    auto notes = Notes();
    const int first = AddFolder(notes, "First", {a, b});
    const int second = AddFolder(notes, "Second", {b});
    EXPECT_NE(first, second);
    ASSERT_TRUE(StoreBrowserNotes(session, notes).ok);
    ASSERT_NE(Notes().FolderOf(a), nullptr);
    EXPECT_EQ(Notes().FolderOf(a)->name, "First");
    EXPECT_EQ(Notes().FolderOf(b)->name, "Second");
    MoveToFolder(notes, {a}, second);
    ASSERT_EQ(notes.folders.size(), 1u) << "an empty folder goes";
    EXPECT_EQ(notes.folders[0].features, (std::vector<std::string>{b, a}));
    MoveToFolder(notes, {a, b}, 0);
    EXPECT_TRUE(notes.folders.empty());
}

TEST_F(BrowserNotesTest, SketchesHideOnceTheyAreUsed) {
    const auto sketch = Sketch(Drawing().Rect({0, 0}, {10, 10}));
    EXPECT_TRUE(IsSketchShown({}, session.ListFeatures(), sketch));
    auto solid = From(FeatureType::ExtrudeSketch, sketch);
    solid.parameters[param::kDistance] = 5.0;
    Add(solid);
    const auto features = session.ListFeatures();
    EXPECT_TRUE(IsSketchUsed(features, sketch));
    EXPECT_FALSE(IsSketchShown({}, features, sketch));
    BrowserNotes notes;
    notes.sharedSketches = {sketch};
    EXPECT_TRUE(IsSketchShown(notes, features, sketch));
    notes.sketchShown = {{sketch, false}};
    EXPECT_FALSE(IsSketchShown(notes, features, sketch)) << "what someone chose counts most";
}

TEST_F(BrowserNotesTest, DamagedRecordsCountAsEmpty) {
    Box(1, 1, 1);
    for (const char* text : {"no json", "[]", R"({"folders":[{"id":"x"}]})", R"({"bodyColors":{"body_1":[1]}})"}) {
        ASSERT_TRUE(session.SetRecord(kBrowserRecord, text).ok);
        EXPECT_EQ(Notes(), BrowserNotes{}) << text;
        EXPECT_EQ(ParseProjectProperties(text), ProjectProperties{}) << text;
    }
}

TEST_F(BrowserNotesTest, SparkVaultKnowsTheSameProperties) {
    ProjectProperties made;
    for (const auto& field : kPropertyFields) {
        made.*field.text = field.name;
    }
    made.own = {{"Color", "Red"}};
    const nlohmann::json document{{"records", {{"project", nlohmann::json::parse(ProjectPropertiesText(made))}}}};
    spark3d::package::PropertyTexts expected{{"Color", "Red"}};
    for (const auto& field : kPropertyFields) {
        if (std::string(field.name) != "Revision") { // Releases give it.
            expected[field.name] = field.name;
        }
    }
    EXPECT_EQ(spark3d::package::PropertyTextsIn(document, spark3d::package::Kind::Part), expected);
}

TEST_F(BrowserNotesTest, ProjectPropertiesAreKept) {
    const ProjectProperties made{"A-100", "B", "Lid", "Closes the box", "Two\nlines"};
    ASSERT_TRUE(StoreProjectProperties(session, made).ok);
    EXPECT_EQ(ParseProjectProperties(session.Record(kProjectRecord)), made);
    ASSERT_TRUE(StoreProjectProperties(session, {}).ok);
    EXPECT_TRUE(session.Record(kProjectRecord).empty());
}

TEST_F(BrowserNotesTest, SketchesCanShowTheirSizesOnTheModel) {
    auto drawing = Drawing().Rect({0, 0}, {40, 20}).Circle({20, 10}, 4.0).Data();
    SketchConstraint width;
    width.id = drawing.nextId++;
    width.kind = SketchConstraintKind::HorizontalDistance;
    width.points = {drawing.points[0].id, drawing.points[1].id};
    width.value = 40.0;
    SketchConstraint hole;
    hole.id = drawing.nextId++;
    hole.kind = SketchConstraintKind::Diameter;
    hole.curves = {drawing.curves.back().id};
    hole.value = 8.0;
    drawing.constraints = {width, hole};
    FeatureNode f;
    f.type = FeatureType::Sketch;
    f.sketch = std::make_shared<const SketchData>(drawing);
    f.parameters = {{param::kPlane, 0.0}, {param::kOffset, 7.0}};
    const auto sketch = Add(f);
    EXPECT_TRUE(SketchSizes(session).empty());

    BrowserNotes notes;
    notes.sketchDimensions = {sketch};
    ASSERT_TRUE(StoreBrowserNotes(session, notes).ok);
    const auto sizes = SketchSizes(session);
    ASSERT_EQ(sizes.size(), 2u);
    EXPECT_TRUE(std::all_of(sizes.begin(), sizes.end(), [](const auto& s) { return s.id < 0; }));
    EXPECT_NE(sizes[0].id, sizes[1].id);
    const auto normal = session.GetFeature(sketch)->plane.normal;
    const auto place = session.GetFeature(sketch)->plane.origin;
    for (const auto& size : sizes) {
        const double off = (size.at.x - place.x) * normal.x + (size.at.y - place.y) * normal.y + (size.at.z - place.z) * normal.z;
        EXPECT_NEAR(off, 0.0, 1e-9) << "it lies in the plane of the sketch";
    }
    EXPECT_NEAR(std::get<spark3d::drawing::ModelSize>(sizes[0].content).value, 40.0, 1e-9);
    EXPECT_NEAR(std::get<spark3d::drawing::ModelSize>(sizes[1].content).value, 8.0, 1e-9);
    ASSERT_TRUE(session.SetSuppressed(sketch, true).ok);
    EXPECT_TRUE(SketchSizes(session).empty());
}

} // namespace
