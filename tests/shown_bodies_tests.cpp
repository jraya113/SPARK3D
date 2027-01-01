// The finished bodies of documents that SPARK3D builds again each time: whether another program can show the model with them.
#include "sketch_model_fixture.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/package/documents.hpp"
#include "spark3d/package/revisions.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace spark3d::tests;
using namespace spark3d::document;
using namespace spark3d;
using nlohmann::json;
namespace fs = std::filesystem;

json ShapesIn(const fs::path& file) {
    const auto reader = package::OpenAt(file);
    const auto text = reader ? reader->Read(package::kShapesEntry) : std::nullopt;
    return text ? json::parse(*text) : json();
}

std::string BytesOf(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

/// What a program sees that knows the parts and shapes.json, but no feature: each body by its ID
std::map<std::string, kernel::Shape> ShownBy(const fs::path& file) {
    std::map<std::string, kernel::Shape> shown;
    ComponentLibrary library;
    const auto state = LoadDocument(file, &library);
    EXPECT_TRUE(state) << state.error;
    for (const auto& f : state.value.features) {
        if (f.type == FeatureType::Component) {
            shown[f.outputBodyId] = kernel::PlaceOnFrame(library.Load(f.componentFile, {}, f.componentCopy)->shape, f.plane).value; // No version
        }
    }
    const json shapes = ShapesIn(file);
    for (const auto& id : shapes.value("removed", std::vector<std::string>())) {
        EXPECT_EQ(shown.erase(id), 1U) << id;
    }
    const auto reader = package::OpenAt(file);
    const auto vec = [](const json& v) { return kernel::Vec3{v.at(0).get<double>(), v.at(1).get<double>(), v.at(2).get<double>()}; };
    for (const auto& body : shapes.value("bodies", json::array())) {
        kernel::Result<kernel::Shape> shape;
        if (body.contains("copyOf")) {
            const auto& place = body.at("place");
            shape = kernel::PlaceOnFrame(shown.at(body.at("copyOf").get<std::string>()),
                                         {vec(place.at("origin")), vec(place.at("normal")), vec(place.at("xDir"))});
        } else {
            shape = kernel::KernelAdapter::DeserializeBrep(reader->Read(body.at("file").get<std::string>()).value());
        }
        EXPECT_TRUE(shape) << shape.error;
        shown[body.at("id").get<std::string>()] = shape.value;
    }
    return shown;
}

void ExpectShownAsBuilt(const fs::path& file, const DocumentSession& session) {
    const auto shown = ShownBy(file);
    EXPECT_EQ(shown.size(), session.ListBodies().size());
    for (const auto& body : session.ListBodies()) {
        ASSERT_TRUE(shown.contains(body.id)) << body.id;
        EXPECT_NEAR(kernel::KernelAdapter::ComputeVolume(shown.at(body.id)).value, body.volume, 1e-6 * body.volume) << body.id;
        const auto box = kernel::KernelAdapter::ComputeBoundingBox(shown.at(body.id)).value;
        for (const auto& [is, should] : {std::pair{box.min, body.bounds.min}, std::pair{box.max, body.bounds.max}}) {
            EXPECT_NEAR(is.x, should.x, 1e-3) << body.id;
            EXPECT_NEAR(is.y, should.y, 1e-3) << body.id;
            EXPECT_NEAR(is.z, should.z, 1e-3) << body.id;
        }
    }
}

class ShownBodiesTest : public SketchModelTest {
protected:
    void SetUp() override {
        folder = fs::temp_directory_path() / (std::string("spark3d_shown_") + ::testing::UnitTest::GetInstance()->current_test_info()->name());
        fs::remove_all(folder);
        fs::create_directories(folder);
        SavePart("plate", 30.0);
    }
    void TearDown() override { fs::remove_all(folder); }

    [[nodiscard]] fs::path At(const std::string& name) const { return folder / (name + ".SPARK"); }

    /// A block of 20 x 10 with a hole beside its middle, so that it looks different from every side
    void SavePart(const std::string& name, double length) const {
        DocumentSession part;
        FeatureNode box;
        box.type = FeatureType::Box;
        box.parameters = {{param::kDx, length}, {param::kDy, 20}, {param::kDz, 10}};
        ASSERT_TRUE(part.AddFeature(box).ok);
        FeatureNode hole;
        hole.type = FeatureType::Hole;
        hole.targetBodyId = "body_1";
        for (const auto& face : part.ListFaces("body_1")) {
            hole.targetFaceId = face.info.normal.z > 0.99 ? face.id : hole.targetFaceId;
        }
        hole.parameters = {{param::kDiameter, 4.0}, {param::kThroughAll, 1.0}, {param::kOffsetU, 6.0}, {param::kOffsetV, 3.0}};
        ASSERT_TRUE(part.AddFeature(hole).ok);
        ASSERT_TRUE(SaveDocument(part.ExportState(), At(name)));
    }

    /// The plate in two versions. Its file has the bodies of "holed", which has one more hole than "plain".
    void SavePartWithVersions() const {
        const auto read = LoadDocument(At("plate"));
        ASSERT_TRUE(read) << read.error;
        DocumentSession part;
        ASSERT_TRUE(part.LoadState(read.value).ok);
        FeatureNode more;
        more.type = FeatureType::Hole;
        more.targetBodyId = "body_1";
        more.targetFaceId = part.ListFeatures().at(1).targetFaceId;
        more.parameters = {{param::kDiameter, 6.0}, {param::kThroughAll, 1.0}, {param::kOffsetU, -8.0}};
        const auto added = part.AddFeature(more);
        ASSERT_TRUE(added.ok) << added.error;
        const auto id = added.affectedFeatureIds.at(0);
        ConfigurationTable table;
        table.features = {id};
        table.rows.resize(2);
        table.rows[0].name = "holed";
        table.rows[0].suppressed[id] = false;
        table.rows[1].name = "plain";
        table.rows[1].suppressed[id] = true;
        table.active = "holed";
        const auto set = part.SetConfigurations(table);
        ASSERT_TRUE(set.ok) << set.error;
        ASSERT_TRUE(SaveDocument(part.ExportState(), At("plate")));
    }

    std::string Place(const std::string& name, kernel::Vec3 at = {}, kernel::Vec3 turned = {}, const std::string& version = {}) {
        FeatureNode f;
        f.type = FeatureType::Component;
        f.componentConfiguration = version;
        f.componentFile = ComponentFileName(At(name));
        f.component = library.Load(f);
        f.plane = PlaceFromAngles(at, turned);
        const auto added = session.AddFeature(f);
        EXPECT_TRUE(added.ok) << added.error;
        return added.ok ? added.affectedBodyIds.at(0) : std::string();
    }

    std::vector<std::string> Row(const std::string& body, int count, double spacing) {
        FeatureNode row;
        row.type = FeatureType::PatternRectangular;
        row.targetBodyId = body;
        row.parameters = {{param::kCountX, count}, {param::kCountY, 1}, {param::kSpacingX, spacing}};
        const auto added = session.AddFeature(row);
        EXPECT_TRUE(added.ok) << added.error;
        return added.affectedBodyIds;
    }

    void Drill(const std::string& body, double diameter = 3.0) {
        FeatureNode hole;
        hole.type = FeatureType::Hole;
        hole.targetBodyId = body;
        hole.targetFaceId = session.ListFaces(body).at(0).id;
        hole.parameters = {{param::kDiameter, diameter}, {param::kDepth, 2.0}};
        const auto added = session.AddFeature(hole);
        ASSERT_TRUE(added.ok) << added.error;
    }

    void Save(LinkedCopies copies = LinkedCopies::Keep) { ASSERT_TRUE(SaveDocument(session.ExportState(), At("machine"), copies)); }

    /// Opens the assembly as another run of the program would, and saves it over itself.
    void SaveAgain() const {
        ComponentLibrary fresh;
        const auto state = LoadDocument(At("machine"), &fresh);
        ASSERT_TRUE(state) << state.error;
        EXPECT_FALSE(state.value.finished) << "Spark Designer builds these bodies itself";
        DocumentSession other;
        ASSERT_TRUE(other.LoadState(state.value).ok);
        ASSERT_TRUE(SaveDocument(other.ExportState(), At("machine")));
    }

    fs::path folder;
    ComponentLibrary library;
};

TEST_F(ShownBodiesTest, AnAssemblyOfPartsAloneStoresNone) {
    Place("plate");
    Place("plate", {100, 0, 0}, {0, 0, 90});
    Save();
    EXPECT_TRUE(ShapesIn(At("machine")).is_null());
}

TEST_F(ShownBodiesTest, CopiesOfAPartSayWhereTheyAre) {
    const auto body = Place("plate", {5, 6, 7}, {10, 20, 30});
    const auto copies = Row(body, 4, 50);
    Save();
    const json shapes = ShapesIn(At("machine"));
    EXPECT_EQ(shapes.at("version"), 3);
    EXPECT_EQ(shapes.at("displayOnly"), true);
    EXPECT_FALSE(shapes.contains("removed"));
    ASSERT_EQ(shapes.at("parts").size(), 1U);
    EXPECT_EQ(shapes.at("parts").at("plate.SPARK"), package::ContentAt(At("plate")));
    ASSERT_EQ(shapes.at("bodies").size(), 3U);
    for (const auto& item : shapes.at("bodies")) {
        EXPECT_EQ(item.at("copyOf"), body);
        EXPECT_FALSE(item.contains("file"));
    }
    ExpectShownAsBuilt(At("machine"), session);
}

TEST_F(ShownBodiesTest, OtherVersionsOfAPartHaveAShape) {
    ASSERT_NO_FATAL_FAILURE(SavePartWithVersions());
    Place("plate"); // As its file is
    const auto first = Place("plate", {0, 100, 0}, {0, 0, 30}, "plain");
    const auto second = Place("plate", {200, 100, 0}, {10, 0, 0}, "plain");
    Place("plate", {0, 200, 0}, {}, "holed");
    ASSERT_GT(session.GetBodyVolume(first).value, session.GetBodyVolume(session.ListBodies().at(0).id).value + 100.0);
    Save();
    json shapes = ShapesIn(At("machine"));
    ASSERT_EQ(shapes.at("bodies").size(), 3U);
    EXPECT_TRUE(shapes.at("bodies").at(0).contains("file"));
    EXPECT_EQ(shapes.at("bodies").at(1).at("copyOf"), first);
    EXPECT_TRUE(shapes.at("bodies").at(2).contains("file"));
    EXPECT_EQ(shapes.at("parts").size(), 1U);
    ExpectShownAsBuilt(At("machine"), session);

    Row(second, 3, 80); // Copies of a copy
    Save();
    shapes = ShapesIn(At("machine"));
    ASSERT_EQ(shapes.at("bodies").size(), 5U);
    for (const auto& item : shapes.at("bodies")) {
        EXPECT_EQ(item.value("copyOf", first), first);
    }
    ExpectShownAsBuilt(At("machine"), session);
    const auto bytes = BytesOf(At("machine"));
    ASSERT_NO_FATAL_FAILURE(SaveAgain());
    EXPECT_TRUE(BytesOf(At("machine")) == bytes);
}

TEST_F(ShownBodiesTest, MirroredAndChangedPartsHaveShapes) {
    const auto body = Place("plate", {10, 0, 0}, {0, 0, 20});
    FeatureNode mirror;
    mirror.type = FeatureType::Mirror;
    mirror.targetBodyId = body;
    mirror.parameters = {{param::kPlane, 0}};
    ASSERT_TRUE(session.AddFeature(mirror).ok);
    const auto drilled = Place("plate", {100, 50, 0}, {0, 0, 45});
    Drill(drilled);
    Row(drilled, 3, 70);
    Save();
    const json shapes = ShapesIn(At("machine"));
    std::map<std::string, int> kinds;
    for (const auto& item : shapes.at("bodies")) {
        ++kinds[item.contains("file") ? "file" : "copy"];
    }
    EXPECT_EQ(kinds["file"], 2); // The mirrored one and the drilled one
    EXPECT_EQ(kinds["copy"], 2);
    ExpectShownAsBuilt(At("machine"), session);
}

TEST_F(ShownBodiesTest, UsedUpPartsAreNamed) {
    const auto a = Place("plate");
    const auto b = Place("plate", {15, 5, 5});
    FeatureNode join;
    join.type = FeatureType::CombineBodies;
    join.targetBodyId = a;
    join.toolBodyIds = {b};
    const auto added = session.AddFeature(join);
    ASSERT_TRUE(added.ok) << added.error;
    Save();
    EXPECT_EQ(ShapesIn(At("machine")).at("removed"), json({b}));
    ExpectShownAsBuilt(At("machine"), session);
}

TEST_F(ShownBodiesTest, AnUnchangedAssemblyIsSavedToTheSameBytes) {
    const auto body = Place("plate", {1.0 / 3.0, 0.1, 7}, {10, 20, 30});
    Row(body, 3, 100.0 / 7.0);
    const auto drilled = Place("plate", {100, 50, 0}, {33, 7, 45});
    Drill(drilled);
    Row(drilled, 3, 70.7);
    Save();
    const auto bytes = BytesOf(At("machine"));
    ASSERT_NO_FATAL_FAILURE(SaveAgain());
    EXPECT_TRUE(BytesOf(At("machine")) == bytes);
    ASSERT_NO_FATAL_FAILURE(SaveAgain());
    EXPECT_TRUE(BytesOf(At("machine")) == bytes);
}

TEST_F(ShownBodiesTest, TheMarkOfAPartShowsThatItChanged) {
    const auto body = Place("plate");
    Row(body, 2, 50);
    Save(LinkedCopies::None);
    const auto marked = ShapesIn(At("machine")).at("parts").at("plate.SPARK").get<std::string>();
    EXPECT_EQ(marked, package::ContentAt(At("plate")));
    SavePart("plate", 60.0);
    EXPECT_NE(marked, package::ContentAt(At("plate")));

    // The session still has the bodies of the old part, and nobody could tell what they were made from.
    Save(LinkedCopies::None);
    EXPECT_TRUE(ShapesIn(At("machine")).is_null());

    ASSERT_NO_FATAL_FAILURE(SaveAgain());
    EXPECT_EQ(ShapesIn(At("machine")).at("parts").at("plate.SPARK"), package::ContentAt(At("plate")));
}

TEST_F(ShownBodiesTest, APartInUseAsACopyIsMarkedAsThatCopy) {
    Row(Place("plate"), 2, 50);
    Save();
    const auto before = ShapesIn(At("machine"));
    const auto bytes = BytesOf(At("machine"));
    SavePart("plate", 60.0); // The assembly goes on with its copy until the user takes the change over.
    ASSERT_NO_FATAL_FAILURE(SaveAgain());
    EXPECT_EQ(ShapesIn(At("machine")), before);
    EXPECT_TRUE(BytesOf(At("machine")) == bytes);
    EXPECT_TRUE(package::OpenAt(At("machine"))->Has("linked/" + before.at("parts").at("plate.SPARK").get<std::string>() + ".SPARK"));
}

TEST_F(ShownBodiesTest, DamagedOnesAreWrittenAnew) {
    const auto drilled = Place("plate");
    Drill(drilled);
    Save();
    const auto bytes = BytesOf(At("machine"));
    std::string problem;
    for (const std::string bad : {"", "{", R"({"version":3,"bodies":7})", R"({"version":3,"bodies":[{"id":"body_1","file":3,"faces":[[]]}]})"}) {
        auto file = package::Container::Load(At("machine"), problem);
        ASSERT_TRUE(file) << problem;
        ASSERT_TRUE(file->SetEntry("", {std::string(package::kShapesEntry), bad, 3}));
        ASSERT_EQ(file->Save(At("machine")), "");
        ASSERT_NO_FATAL_FAILURE(SaveAgain());
        EXPECT_EQ(ShapesIn(At("machine")).at("bodies").size(), 1U) << bad;
        ExpectShownAsBuilt(At("machine"), session);
    }
    EXPECT_EQ(ShapesIn(At("machine")).at("history"), json::parse(package::Reader::Open(bytes)->Read(package::kShapesEntry).value()).at("history"));
}

TEST_F(ShownBodiesTest, UnfoldedSheetMetalIsStored) {
    const auto section = Sketch(Drawing().Chain({{0, 30}, {0, 0}, {60, 0}}, false));
    FeatureNode contour = From(FeatureType::SheetMetalContour, section);
    contour.parameters = {{"thickness", 2}, {"width", 40}, {"bendRadius", 3}, {"kFactor", 0.5}};
    const auto body = BodyOf(Add(contour));
    Save();
    EXPECT_EQ(ShapesIn(At("machine")).at("version"), 2) << "folded";
    FeatureNode unfold = From(FeatureType::SheetMetalUnfold, {}, body);
    unfold.targetFaceId = FaceWhere(body, [](const auto& face) { return face.normal.y > 0.99 && face.centroid.y < 10.0; });
    Add(unfold);
    Save();
    const json shapes = ShapesIn(At("machine"));
    EXPECT_EQ(shapes.at("version"), 3);
    EXPECT_EQ(shapes.at("displayOnly"), true);
    EXPECT_FALSE(shapes.contains("parts"));
    EXPECT_FALSE(shapes.contains("removed"));
    ExpectShownAsBuilt(At("machine"), session);
    const auto bytes = BytesOf(At("machine"));
    ASSERT_NO_FATAL_FAILURE(SaveAgain());
    EXPECT_TRUE(BytesOf(At("machine")) == bytes);
}

TEST_F(ShownBodiesTest, AMoldedPartIsStored) {
    const auto body = Box(60, 40, 20, {0, 0, -20});
    FeatureNode f = From(FeatureType::MoldedPart, {}, body);
    f.targetFaceIds = {FaceWhere(body, [](const auto& face) { return face.normal.z > 0.9; })};
    f.parameters = {{param::kThickness, 2}};
    Add(f);
    Save();
    EXPECT_EQ(ShapesIn(At("machine")).at("version"), 3);
    ExpectShownAsBuilt(At("machine"), session);
    const auto bytes = BytesOf(At("machine"));
    ASSERT_NO_FATAL_FAILURE(SaveAgain());
    EXPECT_TRUE(BytesOf(At("machine")) == bytes);
}

TEST_F(ShownBodiesTest, CopiesHaveTheNameOfTheirPart) {
    FeatureNode f;
    f.type = FeatureType::Component;
    f.name = "plate:1";
    f.componentFile = ComponentFileName(At("plate"));
    f.component = library.Load(f);
    const auto added = session.AddFeature(f);
    ASSERT_TRUE(added.ok) << added.error;
    Place("plate", {0, 100, 0}); // Has no name
    f.name = "plate:3";
    f.plane = PlaceFromAngles({0, 200, 0}, {});
    ASSERT_TRUE(session.AddFeature(f).ok);
    Row(added.affectedBodyIds.at(0), 3, 50.0);
    FeatureNode mirror;
    mirror.type = FeatureType::Mirror;
    mirror.name = "Mirror1";
    mirror.targetBodyId = added.affectedBodyIds.at(0);
    mirror.plane = {{-50, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    const auto mirrored = session.AddFeature(mirror);
    ASSERT_TRUE(mirrored.ok) << mirrored.error;
    Save();
    std::vector<std::string> names;
    const json shapes = ShapesIn(At("machine"));
    for (const auto& body : shapes.at("bodies")) {
        names.push_back(body.at("name").get<std::string>());
    }
    std::sort(names.begin(), names.end());
    EXPECT_EQ(names, (std::vector<std::string>{"plate:2", "plate:4", "plate:5"})) << "plate:3 is taken";
}

} // namespace
