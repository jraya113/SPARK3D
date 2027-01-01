#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/presentation_file.hpp"
#include "spark3d/document/sheet_file.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/package/package.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <limits>
#include <memory>
#include <string>
#include <vector>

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

TEST_F(DocumentFileTest, VeryDeepTextIsAnError) {
    DocumentSession session;
    AddBox(session, 10.0);
    ASSERT_TRUE(spark3d::document::SaveDocument(session.ExportState(), path).ok);
    std::string error;
    std::ifstream in(path, std::ios::binary);
    const std::string bytes(std::istreambuf_iterator<char>(in), {});
    const auto text = spark3d::package::DocumentText(bytes, error);
    ASSERT_TRUE(text) << error;
    const std::string deep = std::string(300000, '[') + std::string(300000, ']');
    // In place of the first value of everything that has a name
    for (std::size_t at = text->find("\":"); at != std::string::npos; at = text->find("\":", at + 1)) {
        std::ofstream(path, std::ios::binary) << text->substr(0, at + 2) << deep << "," << "\"rest\":" << text->substr(at + 2);
        EXPECT_FALSE(spark3d::document::LoadDocument(path).ok);
    }
    // The same in a package, where each kind of file has its own entry, and in a text that is JSON again
    for (const std::string& value : {deep, "\"" + deep + "\""}) {
        const std::string all = "{\"format\":" + value + "}";
        const std::vector<spark3d::package::Entry> entries{{std::string(spark3d::package::kDocumentEntry), all},
                                                            {std::string(spark3d::package::kPresentationEntry), all},
                                                            {std::string(spark3d::package::kDrawingEntry), all}};
        const auto packed = spark3d::package::Write(entries);
        ASSERT_TRUE(packed);
        std::ofstream(path, std::ios::binary) << *packed;
        EXPECT_FALSE(spark3d::document::LoadDocument(path).ok);
        EXPECT_FALSE(spark3d::document::LoadSheetFile(path).ok);
        EXPECT_FALSE(spark3d::document::LoadPresentation(path).ok);
        EXPECT_FALSE(spark3d::package::Reader::Open(*packed)->Read(spark3d::package::kDocumentEntry));
    }
    EXPECT_FALSE(spark3d::package::IsTooDeep(std::string(900, '{') + "\"[[[\\\"[[\""));
    const auto repeated = [](const std::string& part, int count) {
        std::string all;
        for (int i = 0; i < count; ++i) {
            all += part;
        }
        return all;
    };
    // Brackets in a text do not close a list, and a bracket can be written as a number.
    EXPECT_TRUE(spark3d::package::IsTooDeep("{\"a\":\"" + repeated(R"([\"]\",)", 1500) + "\"}"));
    EXPECT_TRUE(spark3d::package::IsTooDeep("{\"a\":\"" + repeated(R"([\"\\\"]\",)", 1500) + "\"}"));
    EXPECT_TRUE(spark3d::package::IsTooDeep("{\"a\":\"" + repeated(R"(\u005B)", 1500) + "\"}"));
    EXPECT_TRUE(spark3d::package::IsTooDeep(repeated("]", 2000) + repeated("[", 1500)));
    EXPECT_FALSE(spark3d::package::IsTooDeep("{\"a\":\"" + repeated(R"([\"[\"],)", 1500) + "\"}"));
}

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
        EXPECT_NE(ParseDocument(text).error.find("not a Spark Designer document"), std::string::npos) << text;
    }
    EXPECT_FALSE(ParseDocument(good.substr(0, good.size() / 2)).ok);

    const auto replaced = [&good](const std::string& from, const std::string& to) {
        std::string text = good;
        text.replace(text.find(from), from.size(), to);
        return text;
    };
    EXPECT_NE(ParseDocument(replaced("\"version\": 3", "\"version\": 4")).error.find("newer version"),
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


std::string BytesOf(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void WriteBytes(const std::filesystem::path& file, const std::string& bytes) {
    std::ofstream(file, std::ios::binary) << bytes;
}

/// The file at `path` with `change` applied to the text of one entry.
template <typename Change>
void ChangeEntry(const std::filesystem::path& path, std::string_view name, const Change& change) {
    namespace package = spark3d::package;
    const std::string bytes = BytesOf(path);
    const auto reader = package::Reader::Open(bytes);
    ASSERT_TRUE(reader);
    std::vector<package::Entry> entries;
    for (const char* entry : {"document.json", "shapes/shapes.json", "shapes/1.brep", "shapes/2.brep"}) {
        if (auto data = reader->Read(entry)) {
            if (entry == name) {
                change(*data);
            }
            entries.push_back({entry, *data});
        }
    }
    WriteBytes(path, *package::Write(entries));
}

void Replace(std::string& text, const std::string& from, const std::string& to) {
    const auto at = text.find(from);
    ASSERT_NE(at, std::string::npos) << from;
    text.replace(at, from.size(), to);
}

/// A plate with a hole and round edges, a second body, and names that were given up.
void MakePlate(DocumentSession& session) {
    FeatureNode plate;
    plate.type = FeatureType::Box;
    plate.parameters = {{param::kDx, 40.0}, {param::kDy, 30.0}, {param::kDz, 5.0}};
    ASSERT_TRUE(session.AddFeature(plate).ok);
    FeatureNode pin;
    pin.type = FeatureType::Cylinder;
    pin.origin = {20.0, 15.0, -5.0};
    pin.outputBodyId = "pin";
    pin.parameters = {{"radius", 4.0}, {"height", 20.0}};
    ASSERT_TRUE(session.AddFeature(pin).ok);
    FeatureNode cut;
    cut.type = FeatureType::Boolean;
    cut.targetBodyId = "body_1";
    cut.toolBodyId = "pin";
    cut.booleanOp = spark3d::kernel::BooleanOp::Cut;
    ASSERT_TRUE(session.AddFeature(cut).ok);
    ASSERT_TRUE(session.ChamferEdges("body_1", {"body_1/edge/5"}, 2.0).ok); // At an angle that rounds
    ASSERT_TRUE(session.FilletEdges("body_1", {"body_1/edge/0", "body_1/edge/2"}, 1.0).ok);
}

void ExpectSameModel(const DocumentSession& a, const DocumentSession& b) {
    const auto bodies = a.ListBodies();
    const auto others = b.ListBodies();
    ASSERT_EQ(bodies.size(), others.size());
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        EXPECT_EQ(bodies[i].id, others[i].id);
        EXPECT_EQ(bodies[i].name, others[i].name);
        EXPECT_NEAR(bodies[i].volume, others[i].volume, 1.0e-9 * bodies[i].volume);
        const auto same = [](const auto& left, const auto& right) {
            ASSERT_EQ(left.size(), right.size());
            for (std::size_t n = 0; n < left.size(); ++n) {
                EXPECT_EQ(left[n].id, right[n].id);
                EXPECT_EQ(left[n].parentId, right[n].parentId);
                EXPECT_EQ(left[n].sourceFeatureId, right[n].sourceFeatureId);
                EXPECT_EQ(left[n].role, right[n].role);
                EXPECT_EQ(left[n].currentIndex, right[n].currentIndex);
            }
        };
        same(a.ListFaces(bodies[i].id), b.ListFaces(bodies[i].id));
        same(a.ListEdges(bodies[i].id), b.ListEdges(bodies[i].id));
    }
}

TEST_F(DocumentFileTest, FinishedBodiesOpenWithoutBeingBuiltAgain) {
    DocumentSession session;
    MakePlate(session);
    ASSERT_TRUE(spark3d::document::SaveDocument(session.ExportState(), path).ok);

    // With another shape in the file, only a body that was not built again has that volume.
    ChangeEntry(path, "shapes/2.brep", [](std::string& text) {
        text = KernelAdapter::SerializeBrep(KernelAdapter::MakeCylinder(4.0, 10.0, {{20.0, 15.0, -5.0}, {0.0, 0.0, 1.0}}).value).value;
    });
    // The sizes of its faces would tell it apart, which older files do not have.
    ChangeEntry(path, "shapes/shapes.json", [](std::string& text) { Replace(text, "\"version\": 2", "\"version\": 1"); });
    auto state = spark3d::document::LoadDocument(path);
    ASSERT_TRUE(state.ok) << state.error;
    ASSERT_TRUE(state.value.finished);
    DocumentSession kept;
    ASSERT_TRUE(kept.LoadState(state.value).ok);
    EXPECT_NEAR(kept.GetBodyVolume("pin").value, session.GetBodyVolume("pin").value / 2.0, 1.0e-6);

    state.value.finished = nullptr;
    DocumentSession built;
    ASSERT_TRUE(built.LoadState(state.value).ok);
    ExpectSameModel(built, session);
}

TEST_F(DocumentFileTest, FinishedBodiesAreLikeBuiltOnesAndCanBeEdited) {
    DocumentSession session;
    MakePlate(session);
    DocumentSession reopened;
    Reopen(session, reopened);
    ExpectSameModel(reopened, session);
    ASSERT_TRUE(reopened.FilletEdges("body_1", {"body_1/edge/6"}, 0.5).ok);
    ASSERT_TRUE(session.FilletEdges("body_1", {"body_1/edge/6"}, 0.5).ok);
    ExpectSameModel(reopened, session);
    ASSERT_TRUE(reopened.SetParameter(session.ListFeatures().front().id, param::kDx, 50.0).ok); // Builds everything
    ASSERT_TRUE(session.SetParameter(session.ListFeatures().front().id, param::kDx, 50.0).ok);
    ExpectSameModel(reopened, session);
}

TEST_F(DocumentFileTest, HistoryWinsOverFinishedBodies) {
    DocumentSession session;
    MakePlate(session);
    ASSERT_TRUE(spark3d::document::SaveDocument(session.ExportState(), path).ok);
    const std::string good = BytesOf(path);

    // Another program changed the history.
    ChangeEntry(path, "document.json", [](std::string& text) { Replace(text, "\"dx\": 40.0", "\"dx\": 80.0"); });
    auto state = spark3d::document::LoadDocument(path);
    ASSERT_TRUE(state.ok) << state.error;
    EXPECT_FALSE(state.value.finished);
    DocumentSession edited;
    ASSERT_TRUE(edited.LoadState(state.value).ok);
    EXPECT_GT(edited.GetBodyVolume("body_1").value, 1.9 * session.GetBodyVolume("body_1").value);

    // Somebody changed the state after it was read, or before it is saved.
    WriteBytes(path, good);
    state = spark3d::document::LoadDocument(path);
    ASSERT_TRUE(state.value.finished);
    state.value.features.front().parameters[param::kDx] = 80.0;
    DocumentSession changed;
    ASSERT_TRUE(changed.LoadState(state.value).ok);
    EXPECT_NEAR(changed.GetBodyVolume("body_1").value, edited.GetBodyVolume("body_1").value, 1.0e-6);
    ASSERT_TRUE(spark3d::document::SaveDocument(state.value, path).ok);
    EXPECT_FALSE(spark3d::document::LoadDocument(path).value.finished);
}

TEST_F(DocumentFileTest, DamagedFinishedBodiesAreBuiltAgain) {
    DocumentSession session;
    MakePlate(session);
    ASSERT_TRUE(spark3d::document::SaveDocument(session.ExportState(), path).ok);
    const std::string good = BytesOf(path);
    const auto expectBuilt = [&](std::string_view entry, const std::function<void(std::string&)>& change) {
        WriteBytes(path, good);
        ChangeEntry(path, entry, change);
        const auto state = spark3d::document::LoadDocument(path);
        ASSERT_TRUE(state.ok) << state.error;
        EXPECT_FALSE(state.value.finished) << entry;
        DocumentSession opened;
        ASSERT_TRUE(opened.LoadState(state.value).ok);
        ExpectSameModel(opened, session);
    };
    expectBuilt("shapes/1.brep", [](std::string& text) { text.resize(text.size() / 2); });
    expectBuilt("shapes/1.brep", [](std::string& text) { text = "nonsense"; });
    expectBuilt("shapes/shapes.json", [](std::string& text) { text = "{"; });
    expectBuilt("shapes/shapes.json", [](std::string& text) { Replace(text, "\"version\": 2", "\"version\": 99"); });
    expectBuilt("shapes/shapes.json", [](std::string& text) { Replace(text, "shapes/2.brep", "shapes/3.brep"); });
    expectBuilt("shapes/shapes.json", [](std::string& text) { Replace(text, "shapes/2.brep", "shapes/1.brep"); });
}

TEST_F(DocumentFileTest, OlderPlainDocumentsStillOpen) {
    DocumentSession session;
    MakePlate(session);
    WriteBytes(path, spark3d::document::SerializeDocument(session.ExportState()).value);
    ASSERT_EQ(BytesOf(path).front(), '{');
    const auto state = spark3d::document::LoadDocument(path);
    ASSERT_TRUE(state.ok) << state.error;
    DocumentSession opened;
    ASSERT_TRUE(opened.LoadState(state.value).ok);
    ExpectSameModel(opened, session);
    // The unpacked entry is such a document.
    const std::string plain = BytesOf(path);
    ASSERT_TRUE(spark3d::document::SaveDocument(session.ExportState(), path).ok);
    EXPECT_TRUE(spark3d::package::IsPackage(BytesOf(path)));
    EXPECT_EQ(spark3d::document::ReadDocumentText(path).value, plain);
}

TEST_F(DocumentFileTest, SavingAnUnchangedDocumentGivesTheSameBytes) {
    DocumentSession session;
    MakePlate(session);
    ASSERT_TRUE(spark3d::document::SaveDocument(session.ExportState(), path).ok);
    const std::string first = BytesOf(path);
    ASSERT_TRUE(spark3d::document::SaveDocument(session.ExportState(), path).ok);
    EXPECT_EQ(BytesOf(path), first);
    DocumentSession reopened;
    Reopen(session, reopened);
    ASSERT_TRUE(spark3d::document::SaveDocument(reopened.ExportState(), path).ok);
    EXPECT_EQ(BytesOf(path), first);
}

TEST_F(DocumentFileTest, DamagedPackagesAreRefused) {
    DocumentSession session;
    MakePlate(session);
    ASSERT_TRUE(spark3d::document::SaveDocument(session.ExportState(), path).ok);
    const std::string good = BytesOf(path);
    WriteBytes(path, good.substr(0, good.size() / 2));
    EXPECT_NE(spark3d::document::LoadDocument(path).error.find("damaged"), std::string::npos);
    std::string flipped = good;
    const std::size_t inside = good.find("document.json") + 100; // In the packed text
    flipped[inside] = static_cast<char>(flipped[inside] ^ 0x55);
    WriteBytes(path, flipped);
    EXPECT_NE(spark3d::document::LoadDocument(path).error.find("damaged"), std::string::npos);
    const std::vector<spark3d::package::Entry> other{{"mimetype", "something else"}};
    WriteBytes(path, *spark3d::package::Write(other));
    EXPECT_NE(spark3d::document::LoadDocument(path).error.find("not a Spark Designer document"), std::string::npos);
}

/// Older programs cut threads that were often drawn wrong, and their files do not say how they were cut.
TEST_F(DocumentFileTest, OldCutThreadsAreBuiltAgain) {
    DocumentSession session;
    MakePlate(session);
    FeatureNode hole;
    hole.type = FeatureType::Hole;
    hole.targetBodyId = "body_1";
    for (const auto& face : session.ListFaces("body_1")) {
        if (face.info.normal.z > 0.99) {
            hole.targetFaceId = face.id;
        }
    }
    hole.parameters = {{param::kDiameter, 6.0}, {param::kPitch, 1.0}, {param::kTapped, 1.0}, {param::kThroughAll, 1.0}, {param::kModeled, 1.0}, {param::kOffsetU, 10.0}};
    const auto made = session.AddFeature(hole);
    ASSERT_TRUE(made.ok) << made.error;
    ASSERT_TRUE(spark3d::document::SaveDocument(session.ExportState(), path).ok);
    EXPECT_TRUE(spark3d::document::LoadDocument(path).value.finished);
    ChangeEntry(path, "shapes/shapes.json", [](std::string& text) { Replace(text, "\"threads\": 2", "\"other\": 2"); });
    const auto old = spark3d::document::LoadDocument(path);
    ASSERT_TRUE(old.ok) << old.error;
    EXPECT_FALSE(old.value.finished);
    DocumentSession opened;
    ASSERT_TRUE(opened.LoadState(old.value).ok);
    ExpectSameModel(opened, session);
}

TEST_F(DocumentFileTest, OnlyImportedShapesAreNotStoredTwice) {
    FeatureNode f;
    f.type = FeatureType::ImportedBody;
    f.importedBrep = std::make_shared<const std::string>(KernelAdapter::SerializeBrep(KernelAdapter::MakeSphere(7.0).value).value);
    DocumentSession session;
    ASSERT_TRUE(session.AddFeature(f).ok);
    ASSERT_TRUE(spark3d::document::SaveDocument(session.ExportState(), path).ok);
    std::string bytes = BytesOf(path);
    EXPECT_FALSE(spark3d::package::Reader::Open(bytes)->Has("shapes/shapes.json"));
    FeatureNode box;
    box.type = FeatureType::Box;
    ASSERT_TRUE(session.AddFeature(box).ok);
    ASSERT_TRUE(spark3d::document::SaveDocument(session.ExportState(), path).ok);
    bytes = BytesOf(path);
    EXPECT_TRUE(spark3d::package::Reader::Open(bytes)->Has("shapes/2.brep"));
}

TEST_F(DocumentFileTest, PackageHoldsAnythingAndRefusesLies) {
    namespace package = spark3d::package;
    std::string noise;
    unsigned value = 1;
    for (int i = 0; i < 700000; ++i) {
        value = value * 1103515245U + 12345U;
        noise += static_cast<char>(value >> 16);
    }
    const std::vector<package::Entry> entries{{"empty", ""}, {"noise", noise}, {"dir/zeros", std::string(3000000, '\0')}};
    std::string bytes = *package::Write(entries);
    EXPECT_LT(bytes.size(), noise.size() + 10000);
    const auto reader = package::Reader::Open(bytes);
    ASSERT_TRUE(reader);
    for (const auto& entry : entries) {
        EXPECT_TRUE(reader->Read(entry.name) == entry.data) << entry.name;
    }
    EXPECT_FALSE(reader->Read("missing"));
    const std::string commented = bytes + "a comment";
    EXPECT_TRUE(package::Reader::Open(commented)->Read("noise") == noise);

    // The directory says that "dir/zeros" is almost 4 GB.
    const auto name = bytes.rfind("dir/zeros");
    for (std::size_t i = 0; i < 3; ++i) {
        bytes[name - 22 + 1 + i] = '\xee';
    }
    EXPECT_FALSE(package::Reader::Open(bytes)->Read("dir/zeros"));
    // No cut or changed byte may crash it.
    const std::vector<package::Entry> small{{"a", "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"}, {"b", "b"}};
    const std::string whole = *package::Write(small);
    for (std::size_t i = 0; i < whole.size(); ++i) {
        for (const int flip : {1, 0x80, 0xff}) {
            std::string changed = whole;
            changed[i] = static_cast<char>(changed[i] ^ flip);
            for (const std::string& bad : {whole.substr(0, i), changed}) {
                if (const auto opened = package::Reader::Open(bad)) {
                    (void)opened->Read("a");
                    (void)opened->Read("b");
                }
            }
        }
    }
}

} // namespace
