// A body that was modeled in an assembly becomes a part with a file of its own.
#include "spark3d/document/body_to_part.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/sketch/parametric_sketch.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>

namespace {

namespace fs = std::filesystem;
namespace param = spark3d::document::param;
using namespace spark3d::document;

class BodyToPartTest : public ::testing::Test {
protected:
    void SetUp() override {
        folder = fs::temp_directory_path() / (std::string("spark3d_make_part_") + ::testing::UnitTest::GetInstance()->current_test_info()->name());
        fs::remove_all(folder);
        fs::create_directories(folder);
        EXPECT_TRUE(session.SetGlobalParameter("Height", "10").ok);
        EXPECT_TRUE(session.SetGlobalParameter("Double", "2 * Height").ok);
        EXPECT_TRUE(session.SetGlobalParameter("Unused", "3").ok);
        first = AddBox(0, "Double");
        second = AddBox(100, "10");
    }
    void TearDown() override { fs::remove_all(folder); }

    std::string AddBox(double x, const std::string& height) {
        FeatureNode f;
        f.type = FeatureType::Box;
        f.origin = {x, 0, 0};
        f.parameters = {{param::kDx, 30}, {param::kDy, 20}, {param::kDz, 10}};
        f.formulas = {{param::kDz, height}};
        const auto added = session.AddFeature(f);
        EXPECT_TRUE(added.ok) << added.error;
        return added.affectedBodyIds.at(0);
    }

    std::string TopEdge(const std::string& body) const {
        for (const auto& e : session.ListEdges(body)) {
            if (std::abs(e.info.start.z - 20) < 1e-6 && std::abs(e.info.end.z - 20) < 1e-6) {
                return e.id;
            }
        }
        return {};
    }

    /// Saves the part and puts it in the place of the body.
    void Make(const std::string& body, const BodyAsPart& made) {
        const auto path = folder / "part.spark3d";
        ASSERT_TRUE(SaveDocument(made.part, path));
        FeatureNode f;
        f.type = FeatureType::Component;
        f.name = "part:1";
        f.componentFile = ComponentFileName(path);
        f.component = library.Load(f);
        ASSERT_TRUE(IsUsable(*f.component)) << f.component->error;
        const auto put = session.PutComponentForBody(body, made.movedFeatureIds, f);
        ASSERT_TRUE(put.ok) << put.error;
    }

    double Volume() const {
        double sum = 0;
        for (const auto& body : session.ListBodies()) {
            sum += body.volume;
        }
        return sum;
    }

    DocumentSession session;
    ComponentLibrary library;
    fs::path folder;
    std::string first;
    std::string second;
};

TEST_F(BodyToPartTest, TheFeaturesMoveIntoThePart) {
    ASSERT_TRUE(session.FilletEdges(first, {TopEdge(first)}, 2).ok);
    ASSERT_TRUE(SetUnit(session, LengthUnit::Inch).ok);
    const double before = Volume();
    const auto made = PartFromBody(session, first);
    ASSERT_TRUE(made) << made.error;
    EXPECT_EQ(made.value.movedFeatureIds.size(), 2u);
    EXPECT_EQ(made.value.part.features.size(), 2u);
    // It takes the parameters that it uses, also those behind them.
    EXPECT_EQ(made.value.part.parameterExpressions.size(), 2u);
    EXPECT_FALSE(made.value.part.parameterExpressions.contains("Unused"));

    Make(first, made.value);
    ASSERT_EQ(session.ListFeatures().size(), 2u);
    EXPECT_EQ(session.ListFeatures().back().type, FeatureType::Component);
    EXPECT_EQ(session.ListBodies().size(), 2u);
    EXPECT_NEAR(Volume(), before, 1e-6);

    DocumentSession part;
    ASSERT_TRUE(part.LoadState(LoadDocument(folder / "part.spark3d").value).ok);
    EXPECT_EQ(UnitOf(part), LengthUnit::Inch);
    EXPECT_TRUE(part.SetGlobalParameter("Height", "15").ok) << "the part can still be changed";

    ASSERT_TRUE(session.Undo().ok); // One step
    EXPECT_EQ(session.ListFeatures().size(), 3u);
}

TEST_F(BodyToPartTest, FeaturesThatOthersNeedStay) {
    // The second body is cut with another one, which stays.
    FeatureNode cut;
    cut.type = FeatureType::CombineBodies;
    cut.targetBodyId = second;
    first = AddBox(110, "10");
    cut.toolBodyIds = {first};
    cut.booleanOp = spark3d::kernel::BooleanOp::Cut;
    cut.parameters = {{param::kKeepTools, 1}};
    const auto added = session.AddFeature(cut);
    ASSERT_TRUE(added.ok) << added.error;
    const auto bodies = session.ListBodies().size();
    const double before = Volume();
    const auto made = PartFromBody(session, first);
    ASSERT_TRUE(made) << made.error;
    EXPECT_TRUE(made.value.movedFeatureIds.empty());
    ASSERT_EQ(made.value.part.features.size(), 1u);
    EXPECT_EQ(made.value.part.features[0].type, FeatureType::ImportedBody);
    Make(first, made.value);
    EXPECT_EQ(session.ListBodies().size(), bodies);
    EXPECT_NEAR(Volume(), before, 1e-6);
    EXPECT_FALSE(session.GetBodyShape(first)) << "the component took its place";

    // The same is true for the cut body: the first one still needs its own box.
    const auto other = PartFromBody(session, second);
    ASSERT_TRUE(other) << other.error;
    EXPECT_TRUE(other.value.movedFeatureIds.empty());

    // A saved assembly keeps it.
    const auto path = folder / "assembly.spark3d";
    ASSERT_TRUE(SaveDocument(session.ExportState(), path));
    DocumentSession again;
    ASSERT_TRUE(again.LoadState(LoadDocument(path, &library).value).ok);
    EXPECT_EQ(again.ListBodies().size(), bodies);
}

TEST_F(BodyToPartTest, APartIsNotMadeTwice) {
    const auto made = PartFromBody(session, first);
    ASSERT_TRUE(made);
    Make(first, made.value);
    const auto again = PartFromBody(session, session.ListBodies().back().id);
    ASSERT_FALSE(again);
    EXPECT_NE(again.error.find("already"), std::string::npos);
    EXPECT_FALSE(PartFromBody(session, "none"));
}

TEST_F(BodyToPartTest, EdgesAroundASketchAreCopiedWithoutALink) {
    spark3d::sketch::FaceSketch plane;
    plane.SetPlane({});
    const auto edges = plane.ProjectShape(session.GetBodyShape(first).value);
    EXPECT_EQ(edges.size(), 12u);
    EXPECT_TRUE(std::all_of(edges.begin(), edges.end(), [](const auto& e) { return e.valid && e.edgeId.empty() && e.bodyId.empty(); }));
}

TEST_F(BodyToPartTest, TheShapeOfAFileIsReadWithoutItsLinkedFiles) {
    const auto part = folder / "alone.spark3d";
    ASSERT_TRUE(SaveDocument(session.ExportState(), part));
    const auto shape = ReadPartShape(part);
    ASSERT_TRUE(shape) << shape.error;
    EXPECT_FALSE(ReadPartShape(folder / "missing.spark3d"));

    DocumentSession assembly;
    FeatureNode f;
    f.type = FeatureType::Component;
    f.name = "alone:1";
    f.componentFile = ComponentFileName(part);
    f.component = library.Load(f);
    ASSERT_TRUE(IsUsable(*f.component)) << f.component->error;
    ASSERT_TRUE(assembly.AddFeature(f).ok);
    const auto path = folder / "assembly.spark3d";
    ASSERT_TRUE(SaveDocument(assembly.ExportState(), path));
    EXPECT_FALSE(ReadPartShape(path)) << "It would look at another file";

    std::ofstream(folder / "broken.spark3d") << std::string(200000, '[');
    EXPECT_FALSE(ReadPartShape(folder / "broken.spark3d"));
}

} // namespace
