#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <string>

namespace {

namespace param = spark3d::document::param;
using spark3d::document::DocumentSession;
using spark3d::document::DocumentState;
using spark3d::document::FeatureNode;
using spark3d::document::FeatureType;
using spark3d::kernel::KernelAdapter;

class DocumentFileTest : public ::testing::Test {
protected:
    void SetUp() override {
        const auto* test = ::testing::UnitTest::GetInstance()->current_test_info();
        folder = std::filesystem::temp_directory_path() / (std::string("spark3d_file_") + test->name());
        std::filesystem::remove_all(folder);
        std::filesystem::create_directories(folder);
        path = folder / "part.spark3d";
    }
    void TearDown() override { std::filesystem::remove_all(folder); }

    static std::string AddBox(DocumentSession& session, double size) {
        FeatureNode f;
        f.type = FeatureType::Box;
        f.name = "Käse \"box\"";
        f.parameters = {{param::kDx, size}, {param::kDy, size}, {param::kDz, 0.1 + 0.2}};
        const auto result = session.AddFeature(f);
        EXPECT_TRUE(result.ok) << result.error;
        return result.affectedBodyIds.at(0);
    }

    /// Saves, reads back and loads into a new session.
    void Reopen(const DocumentSession& from, DocumentSession& to) const {
        const auto saved = spark3d::document::SaveDocument(from.ExportState(), path);
        ASSERT_TRUE(saved.ok) << saved.error;
        const auto read = spark3d::document::LoadDocument(path);
        ASSERT_TRUE(read.ok) << read.error;
        const auto loaded = to.LoadState(read.value);
        ASSERT_TRUE(loaded.ok) << loaded.error;
    }

    std::filesystem::path folder;
    std::filesystem::path path;
};

TEST_F(DocumentFileTest, ReopenedDocumentIsTheSameAndCanBeEdited) {
    DocumentSession session;
    const auto body = AddBox(session, 40);
    ASSERT_TRUE(session.FilletEdges(body, {session.ListEdges(body).at(0).id}, 0.05).ok);
    FeatureNode hole;
    hole.type = FeatureType::Hole;
    hole.targetBodyId = body;
    for (const auto& face : session.ListFaces(body)) {
        if (face.info.normal.z > 0.99) {
            hole.targetFaceId = face.id;
        }
    }
    hole.parameters = {{param::kDiameter, 1.0}, {param::kThroughAll, 1.0}};
    const auto drilled = session.AddFeature(hole);
    ASSERT_TRUE(drilled.ok) << drilled.error;
    ASSERT_TRUE(session.SetGlobalParameter("Wide", "30").ok);
    ASSERT_TRUE(session.SetGlobalParameter("Around", "Wide * 2").ok);
    ASSERT_TRUE(session.BindFeatureParameter(session.ListFeatures().front().id, "dx", "Around").ok);
    ASSERT_TRUE(session.AssignBoundaryGroup("fixed", body, {session.ListFaces(body).at(0).id}));

    DocumentSession reopened;
    Reopen(session, reopened);
    ASSERT_EQ(reopened.ListFeatures().size(), session.ListFeatures().size());
    EXPECT_EQ(reopened.ListFeatures().front().name, "Käse \"box\"");
    EXPECT_EQ(reopened.ListFeatures().front().parameters, session.ListFeatures().front().parameters);
    EXPECT_DOUBLE_EQ(reopened.GetBodyVolume(body).value, session.GetBodyVolume(body).value);
    const auto before = session.ListFaces(body);
    const auto after = reopened.ListFaces(body);
    ASSERT_EQ(after.size(), before.size());
    for (std::size_t i = 0; i < before.size(); ++i) {
        EXPECT_EQ(after[i].id, before[i].id);
    }
    EXPECT_EQ(reopened.ResolveBoundaryFaceIndices("fixed"), session.ResolveBoundaryFaceIndices("fixed"));

    // The equations still work, and new features do not reuse old IDs.
    ASSERT_TRUE(session.SetGlobalParameter("Wide", "25").ok);
    ASSERT_TRUE(reopened.SetGlobalParameter("Wide", "25").ok);
    EXPECT_DOUBLE_EQ(reopened.GetBodyVolume(body).value, session.GetBodyVolume(body).value);
    EXPECT_EQ(AddBox(reopened, 5), AddBox(session, 5));
}

TEST_F(DocumentFileTest, ImportedGeometryIsSaved) {
    const auto shape = KernelAdapter::MakeSphere(7.0);
    FeatureNode f;
    f.type = FeatureType::ImportedBody;
    f.importedBrep = std::make_shared<const std::string>(KernelAdapter::SerializeBrep(shape.value).value);
    DocumentSession session;
    const auto added = session.AddFeature(f);
    ASSERT_TRUE(added.ok) << added.error;

    DocumentSession reopened;
    Reopen(session, reopened);
    EXPECT_NEAR(reopened.GetBodyVolume(added.affectedBodyIds.at(0)).value,
                KernelAdapter::ComputeVolume(shape.value).value, 1.0e-9);
}

TEST_F(DocumentFileTest, OpeningClearsUndoAndAFailedOpenChangesNothing) {
    DocumentSession session;
    AddBox(session, 10);
    auto state = session.ExportState();
    const auto id = session.ContentId();
    ASSERT_TRUE(session.LoadState(state).ok);
    EXPECT_FALSE(session.CanUndo());
    EXPECT_NE(session.ContentId(), id);

    state.features.front().parameters["dx"] = -1.0;
    const auto unchanged = session.ContentId();
    EXPECT_FALSE(session.LoadState(state).ok);
    EXPECT_EQ(session.ListBodies().size(), 1u);
    EXPECT_EQ(session.ContentId(), unchanged);
    AddBox(session, 10); // The session still works, and so does undo.
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(session.ListBodies().size(), 1u);
    EXPECT_EQ(session.ContentId(), unchanged);

    session.Reset();
    EXPECT_TRUE(session.ListFeatures().empty());
    EXPECT_FALSE(session.CanUndo());
    EXPECT_EQ(AddBox(session, 10), "body_1");
}

TEST_F(DocumentFileTest, ContentIdFollowsUndoAndRedo) {
    DocumentSession session;
    AddBox(session, 10);
    const auto one = session.ContentId();
    AddBox(session, 20);
    const auto two = session.ContentId();
    EXPECT_NE(one, two);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(session.ContentId(), one);
    ASSERT_TRUE(session.Redo().ok);
    EXPECT_EQ(session.ContentId(), two);
    ASSERT_TRUE(session.Undo().ok);
    AddBox(session, 30);
    EXPECT_NE(session.ContentId(), two);
}

TEST_F(DocumentFileTest, DamagedOrForeignFilesAreRefused) {
    using spark3d::document::ParseDocument;
    DocumentSession session;
    AddBox(session, 10);
    const std::string good = spark3d::document::SerializeDocument(session.ExportState()).value;
    ASSERT_TRUE(ParseDocument(good).ok);

    for (const char* text : {"", "ISO-10303-21;", "[]", "{}", "null", "{\"format\":\"other\"}"}) {
        EXPECT_NE(ParseDocument(text).error.find("not a SPARK3D document"), std::string::npos) << text;
    }
    EXPECT_FALSE(ParseDocument(good.substr(0, good.size() / 2)).ok);

    const auto replaced = [&good](const std::string& from, const std::string& to) {
        std::string text = good;
        text.replace(text.find(from), from.size(), to);
        return text;
    };
    EXPECT_NE(ParseDocument(replaced("\"version\": 1", "\"version\": 2")).error.find("newer version"),
              std::string::npos);
    EXPECT_NE(ParseDocument(replaced("\"Box\"", "\"Teapot\"")).error.find("Teapot"), std::string::npos);
    EXPECT_NE(ParseDocument(replaced("\"features\"", "\"other\"")).error.find("damaged"), std::string::npos);
}

TEST_F(DocumentFileTest, AFailedSaveKeepsTheOldFile) {
    DocumentSession session;
    AddBox(session, 10);
    auto state = session.ExportState();
    ASSERT_TRUE(spark3d::document::SaveDocument(state, path).ok);

    state.features.front().parameters["dx"] = std::numeric_limits<double>::quiet_NaN();
    EXPECT_FALSE(spark3d::document::SaveDocument(state, path).ok);
    EXPECT_TRUE(spark3d::document::LoadDocument(path).ok);
    EXPECT_FALSE(spark3d::document::SaveDocument(session.ExportState(), folder / "missing" / "a.spark3d").ok);
    // No temporary files are left behind.
    EXPECT_EQ(std::distance(std::filesystem::directory_iterator(folder), std::filesystem::directory_iterator()), 1);
}

} // namespace
