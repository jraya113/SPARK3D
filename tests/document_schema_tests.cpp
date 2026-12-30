// Files of older versions, JSON in place of texts, names of faces that survive another order, and links between the
// documents of one file.
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/linked_file.hpp"
#include "spark3d/document/presentation_file.hpp"
#include "spark3d/document/sheet_file.hpp"
#include "spark3d/package/documents.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;
namespace param = spark3d::document::param;
namespace package = spark3d::package;
using namespace spark3d::document;
using nlohmann::json;

class DocumentSchemaTest : public ::testing::Test {
protected:
    void SetUp() override {
        folder = fs::temp_directory_path() / (std::string("spark3d_schema_") + ::testing::UnitTest::GetInstance()->current_test_info()->name());
        fs::remove_all(folder);
        fs::create_directories(folder);
        file = folder / "Pump.SPARK";
    }
    void TearDown() override { fs::remove_all(folder); }

    static std::string AddBox(DocumentSession& session, double x, double y, double z) {
        FeatureNode f;
        f.type = FeatureType::Box;
        f.parameters = {{param::kDx, x}, {param::kDy, y}, {param::kDz, z}};
        const auto result = session.AddFeature(f);
        EXPECT_TRUE(result.ok) << result.error;
        return result.ok ? result.affectedBodyIds.at(0) : std::string();
    }

    static std::string FaceWith(const DocumentSession& session, const std::string& body, double normalZ) {
        for (const auto& face : session.ListFaces(body)) {
            if (face.info.normal.z * normalZ > 0.99) {
                return face.id;
            }
        }
        return {};
    }

    static void SavePart(const fs::path& address, double length) {
        DocumentSession session;
        AddBox(session, length, 20.0, 10.0);
        const auto saved = SaveDocument(session.ExportState(), address);
        ASSERT_TRUE(saved.ok) << saved.error;
    }

    /// Saves an assembly with one of each of these parts.
    static void SaveAssembly(const fs::path& address, const std::vector<fs::path>& parts) {
        ComponentLibrary library;
        DocumentSession session;
        for (const auto& part : parts) {
            FeatureNode f;
            f.type = FeatureType::Component;
            f.componentFile = ComponentFileName(part);
            f.component = library.Load(f.componentFile);
            const auto placed = session.AddFeature(f);
            ASSERT_TRUE(placed.ok) << placed.error;
        }
        const auto saved = SaveDocument(session.ExportState(), address);
        ASSERT_TRUE(saved.ok) << saved.error;
    }

    static double VolumeOf(const fs::path& address) {
        const auto state = LoadDocument(address);
        DocumentSession session;
        if (!state || !session.LoadState(state.value).ok) {
            return -1.0;
        }
        double volume = 0.0;
        for (const auto& body : session.ListBodies()) {
            volume += body.volume;
        }
        return volume;
    }

    static json Entry(const fs::path& address, std::string_view name) {
        return json::parse(package::OpenAt(address)->Read(name).value());
    }

    /// Changes the list of the finished bodies, and leaves everything else as it is.
    static void ChangeShapes(const fs::path& address, const std::function<void(json&)>& change) {
        const auto reader = package::OpenAt(address);
        std::vector<package::Entry> entries;
        for (const auto& name : reader->Names()) {
            auto text = reader->Read(name).value();
            if (name == package::kShapesEntry) {
                json j = json::parse(text);
                change(j);
                text = j.dump();
            }
            if (name != package::kManifestEntry) {
                entries.push_back({name, text});
            }
        }
        ASSERT_EQ(package::SaveAt(address, package::Kind::Part, entries), "");
    }

    fs::path folder;
    fs::path file;
};

} // namespace

TEST_F(DocumentSchemaTest, AHoleOfVersionOneStaysWhereItWas) {
    DocumentSession session;
    const auto body = AddBox(session, 40.0, 30.0, 5.0);
    for (const double at : {-10.0, 8.0}) {
        FeatureNode hole;
        hole.type = FeatureType::Hole;
        hole.targetBodyId = body;
        hole.targetFaceId = FaceWith(session, body, 1.0);
        hole.placedFromArea = true; // What version 1 did, and did not write down
        hole.parameters = {{param::kDiameter, 6.0}, {param::kThroughAll, 1.0}, {param::kOffsetU, at}, {param::kOffsetV, 0.0}};
        const auto drilled = session.AddFeature(hole);
        ASSERT_TRUE(drilled.ok) << drilled.error;
    }
    json old = json::parse(SerializeDocument(session.ExportState()).value);
    EXPECT_EQ(old.at("version"), kDocumentFileVersion);
    old["version"] = 1;
    for (auto& feature : old.at("features")) {
        feature.erase("placedFromArea");
    }
    std::ofstream(file) << old.dump();

    const auto read = LoadDocument(file);
    ASSERT_TRUE(read.ok) << read.error;
    EXPECT_FALSE(read.value.features.at(0).placedFromArea) << "A box has no place on a face";
    EXPECT_TRUE(read.value.features.at(1).placedFromArea);
    EXPECT_TRUE(read.value.features.at(2).placedFromArea);
    DocumentSession opened;
    ASSERT_TRUE(opened.LoadState(read.value).ok);
    EXPECT_NEAR(opened.GetBodyVolume(body).value, session.GetBodyVolume(body).value, 1.0e-6);
    const auto before = session.ListFaces(body);
    const auto after = opened.ListFaces(body);
    ASSERT_EQ(before.size(), after.size());
    for (std::size_t i = 0; i < before.size(); ++i) {
        EXPECT_NEAR(before[i].info.centroid.x, after[i].info.centroid.x, 1.0e-6);
    }

    for (const int version : {0, -1, kDocumentFileVersion + 1}) {
        old["version"] = version;
        EXPECT_FALSE(ParseDocument(old.dump()).ok) << version;
    }
    old["version"] = 2; // Without the sign, version 2 counts from the middle of the face.
    EXPECT_FALSE(ParseDocument(old.dump()).value.features.at(1).placedFromArea);
}

TEST_F(DocumentSchemaTest, TextsThatAreJsonStandAsJson) {
    DocumentSession session;
    AddBox(session, 10.0, 10.0, 10.0);
    auto state = session.ExportState();
    const std::map<std::string, std::string> texts{{"drawing", R"({"scale":0.5,"sheets":[1,2.5,"a"]})"},
                                                   {"list", "[]"},
                                                   {"spaced", "{ \"a\": 1 }"}, // Would not come back letter by letter
                                                   {"half", "{\"a\":"},
                                                   {"twice", R"({"a":1,"a":2})"},
                                                   {"number", "42"},
                                                   {"plain", "Steel"},
                                                   {"quoted", "\"Steel\""},
                                                   {"none", ""}};
    state.properties = texts;
    state.records = texts;
    ASSERT_TRUE(SaveDocument(state, file).ok);
    const json j = Entry(file, "document.json");
    EXPECT_EQ(j.at("properties").at("drawing").at("scale"), 0.5);
    EXPECT_TRUE(j.at("records").at("list").is_array());
    EXPECT_TRUE(j.at("records").at("spaced").is_string());
    EXPECT_EQ(j.at("properties").at("number"), "42");
    const auto read = LoadDocument(file);
    ASSERT_TRUE(read.ok) << read.error;
    EXPECT_EQ(read.value.properties, texts);
    EXPECT_EQ(read.value.records, texts);

    // The texts of older files mean the same.
    json old = j;
    old["version"] = 2;
    old["properties"] = texts;
    old["records"] = texts;
    EXPECT_EQ(ParseDocument(old.dump()).value.properties, texts);
    EXPECT_EQ(ParseDocument(old.dump()).value.records, texts);
}

TEST_F(DocumentSchemaTest, NamesFindTheirFacesInAnotherOrder) {
    DocumentSession session;
    const auto body = AddBox(session, 40.0, 30.0, 5.0);
    ASSERT_TRUE(session.FilletEdges(body, {session.ListEdges(body).at(0).id}, 2.0).ok);
    ASSERT_TRUE(SaveDocument(session.ExportState(), file).ok);
    const auto faces = session.ListFaces(body);
    const auto edges = session.ListEdges(body);
    const auto expectSame = [&](const char* what) {
        const auto read = LoadDocument(file);
        ASSERT_TRUE(read.ok) << read.error;
        ASSERT_TRUE(read.value.finished) << what;
        DocumentSession opened;
        ASSERT_TRUE(opened.LoadState(read.value).ok);
        const auto check = [&](const auto& before, const auto& after) {
            ASSERT_EQ(before.size(), after.size());
            for (std::size_t i = 0; i < before.size(); ++i) {
                EXPECT_EQ(before[i].id, after[i].id) << what;
                EXPECT_EQ(before[i].currentIndex, after[i].currentIndex) << what;
            }
        };
        check(faces, opened.ListFaces(body));
        check(edges, opened.ListEdges(body));
    };
    expectSame("as it was saved");
    const std::string original = Entry(file, package::kShapesEntry).dump();
    const auto change = [&](const std::function<void(json&)>& how) {
        ChangeShapes(file, [&](json& j) {
            j = json::parse(original);
            how(j.at("bodies").at(0));
        });
    };
    change([](json& b) { // Two entries change places, and say so.
        std::swap(b["faces"][1], b["faces"][4]);
        std::swap(b["edges"][2], b["edges"][7]);
    });
    expectSame("in another order");
    change([](json& b) { // Another version of Open CASCADE counts in another way.
        std::swap(b["faces"][1]["mapIndex"], b["faces"][4]["mapIndex"]);
        std::swap(b["edges"][2]["mapIndex"], b["edges"][7]["mapIndex"]);
    });
    expectSame("with other numbers");
    change([](json& b) {
        for (auto& face : b["faces"]) {
            face["mapIndex"] = 1000;
        }
    });
    expectSame("without numbers");

    // A face that is nowhere: the features build the bodies again.
    change([](json& b) { b["faces"][3]["sig"]["area"] = 1.0; });
    EXPECT_FALSE(LoadDocument(file).value.finished);
    change([](json& b) { b["faces"][3]["sig"] = "damaged"; });
    EXPECT_FALSE(LoadDocument(file).value.finished);

    // Files from before had only the order.
    ChangeShapes(file, [&](json& j) {
        j = json::parse(original);
        j["version"] = 1;
        for (const char* list : {"faces", "edges"}) {
            for (auto& item : j["bodies"][0][list]) {
                item.erase("mapIndex");
                item.erase("sig");
            }
        }
    });
    expectSame("of version 1");
}

TEST_F(DocumentSchemaTest, AnAssemblyAndItsPartsInOneFile) {
    const auto block = file / "parts" / "Block.SPARK";
    const auto bolt = folder / "Bolt.SPARK"; // Used by other assemblies as well, so it has its own file
    SavePart(bolt, 1.0);
    SaveAssembly(file, {});
    SavePart(block, 2.0);
    SaveAssembly(file, {block, bolt});
    EXPECT_NEAR(VolumeOf(file), 600.0, 1.0e-6);
    const json features = Entry(file, "document.json").at("features");
    EXPECT_EQ(features.at(0).at("component"), "#parts/Block");
    EXPECT_EQ(features.at(1).at("component"), "Bolt.SPARK");

    // The file can have another name and another place, as long as the bolt comes along.
    fs::create_directories(folder / "new");
    const auto moved = folder / "new" / "Other.SPARK";
    fs::rename(file, moved);
    fs::rename(bolt, folder / "new" / "Bolt.SPARK");
    EXPECT_NEAR(VolumeOf(moved), 600.0, 1.0e-6);

    // An assembly of another file can use the part as well.
    const auto outside = folder / "Outside.SPARK";
    SaveAssembly(outside, {moved / "parts" / "Block.SPARK"});
    EXPECT_EQ(Entry(outside, "document.json").at("features").at(0).at("component"), "new/Other.SPARK/parts/Block.SPARK");
    EXPECT_NEAR(VolumeOf(outside), 400.0, 1.0e-6);
}

TEST_F(DocumentSchemaTest, OnlyTheChangedPartOfAFileCounts) {
    const auto a = file / "parts" / "A.SPARK";
    const auto b = file / "parts" / "B.SPARK";
    SaveAssembly(file, {});
    SavePart(a, 1.0);
    SavePart(b, 2.0);
    SaveAssembly(file, {a, b});
    ComponentLibrary library;
    const auto partA = library.Load(ComponentFileName(a));
    const auto partB = library.Load(ComponentFileName(b));
    const auto whole = library.Load(ComponentFileName(file));
    ASSERT_TRUE(IsUsable(*partA) && IsUsable(*partB) && IsUsable(*whole));
    EXPECT_FALSE(library.HasChanged(*whole));
    SavePart(b, 5.0);
    EXPECT_FALSE(library.HasChanged(*partA));
    EXPECT_TRUE(library.HasChanged(*partB));
    EXPECT_TRUE(library.HasChanged(*whole)) << "It has a part that changed";
    SavePart(b, 2.0);
    EXPECT_FALSE(library.HasChanged(*partB)) << "It is again as it was";
}

TEST_F(DocumentSchemaTest, DrawingsAndPresentationsInTheSameFile) {
    SavePart(file, 1.0);
    const auto drawing = file / "drawings" / "Pump.SPARK";
    const auto show = file / "presentations" / "Pump.SPARK";
    SheetFile sheets;
    sheets.models = {{0, ComponentFileName(file)}};
    sheets.properties = {{"drawing", R"({"sheets":[]})"}};
    ASSERT_TRUE(SaveSheetFile(sheets, drawing).ok);
    PresentationFile presentation;
    presentation.model = ComponentFileName(file);
    presentation.views.Add({});
    ASSERT_TRUE(SavePresentation(presentation, show).ok);

    EXPECT_EQ(Entry(drawing, "drawing.json").at("models").at(0).at("file"), "#");
    EXPECT_TRUE(Entry(drawing, "drawing.json").at("properties").at("drawing").is_object());
    const auto readSheets = LoadSheetFile(drawing);
    ASSERT_TRUE(readSheets.ok) << readSheets.error;
    EXPECT_EQ(readSheets.value.models, sheets.models);
    EXPECT_EQ(readSheets.value.properties, sheets.properties);
    const auto readShow = LoadPresentation(show);
    ASSERT_TRUE(readShow.ok) << readShow.error;
    EXPECT_EQ(readShow.value.model, presentation.model);
    EXPECT_NEAR(VolumeOf(file), 200.0, 1.0e-6);
    EXPECT_FALSE(LoadDocument(drawing).ok);
    EXPECT_FALSE(LoadSheetFile(file).ok);
}

TEST_F(DocumentSchemaTest, ALinkCannotLeaveItsFile) {
    const auto here = ComponentFileName(file);
    EXPECT_EQ(LinkedFile(file, "#"), here);
    EXPECT_EQ(LinkedFile(file / "parts" / "A.SPARK", "#parts/B"), here + "/parts/B.SPARK");
    EXPECT_EQ(LinkedFile(file / "parts" / "A.SPARK", "Bolt.SPARK"), ComponentFileName(folder / "Bolt.SPARK"));
    // These are the names of files that begin with "#".
    EXPECT_EQ(LinkedFile(file, "#1.SPARK"), ComponentFileName(folder / "#1.SPARK"));
    EXPECT_EQ(LinkedFile(file, "#parts/../../x"), ComponentFileName(folder / "#parts/../../x"));
}
