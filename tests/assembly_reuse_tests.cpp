// iMates, parts that follow the assembly, and cuts through several parts.
#include "spark3d/document/adaptive_parts.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/imates.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <numbers>
#include <string>

namespace {

namespace fs = std::filesystem;
namespace param = spark3d::document::param;
using namespace spark3d::document;
using spark3d::kernel::Vec3;

class AssemblyReuseTest : public ::testing::Test {
protected:
    void SetUp() override {
        folder = fs::temp_directory_path() / (std::string("spark3d_reuse_") + ::testing::UnitTest::GetInstance()->current_test_info()->name());
        fs::remove_all(folder);
        fs::create_directories(folder);
    }
    void TearDown() override { fs::remove_all(folder); }

    static std::string AddBox(DocumentSession& session, double dx, double dy, double dz, Vec3 origin = {}) {
        FeatureNode f;
        f.type = FeatureType::Box;
        f.origin = origin;
        f.parameters = {{param::kDx, dx}, {param::kDy, dy}, {param::kDz, dz}};
        const auto result = session.AddFeature(f);
        EXPECT_TRUE(result.ok) << result.error;
        return result.ok ? result.affectedBodyIds.at(0) : std::string();
    }
    static std::string Face(const DocumentSession& session, const std::string& body, Vec3 normal) {
        for (const auto& f : session.ListFaces(body)) {
            const auto& n = f.info.normal;
            if (n.x * normal.x + n.y * normal.y + n.z * normal.z > 0.99) {
                return f.id;
            }
        }
        ADD_FAILURE() << "no such face";
        return {};
    }
    fs::path Save(const DocumentSession& session, const char* name) const {
        const auto path = folder / name;
        const auto saved = SaveDocument(session.ExportState(), path);
        EXPECT_TRUE(saved.ok) << saved.error;
        return path;
    }
    std::string Place(DocumentSession& session, const fs::path& path, Vec3 at, bool grounded = false) {
        FeatureNode f;
        f.type = FeatureType::Component;
        f.componentFile = ComponentFileName(path);
        f.component = library.Load(f.componentFile);
        f.plane = PlaceFromAngles(at, {});
        f.parameters[param::kGrounded] = grounded ? 1.0 : 0.0;
        const auto result = session.AddFeature(f);
        EXPECT_TRUE(result.ok) << result.error;
        return result.ok ? result.affectedBodyIds.at(0) : std::string();
    }

    fs::path folder;
    ComponentLibrary library;
    const Vec3 up{0, 0, 1};
    const Vec3 down{0, 0, -1};
    const Vec3 right{1, 0, 0};
    const Vec3 left{-1, 0, 0};
};

TEST_F(AssemblyReuseTest, IMatesConnectPartsWithTheSameName) {
    DocumentSession base;
    const auto plate = AddBox(base, 50, 50, 10);
    ASSERT_TRUE(WriteIMates(base, {{"Seat", ConstraintKind::Mate, Face(base, plate, up), 1.0}, {"Side", ConstraintKind::Flush, Face(base, plate, right)}, {"Other", ConstraintKind::Mate, Face(base, plate, down)}}).ok);
    DocumentSession block;
    const auto body = AddBox(block, 20, 20, 20);
    ASSERT_TRUE(WriteIMates(block, {{"seat", ConstraintKind::Mate, Face(block, body, down), 2.0}, {"Side", ConstraintKind::Flush, Face(block, body, right)}, {"Other", ConstraintKind::Flush, Face(block, body, up)}}).ok);
    const auto platePath = Save(base, "plate.spark3d");
    const auto blockPath = Save(block, "block.spark3d");

    DocumentSession session;
    Place(session, platePath, {}, true);
    EXPECT_TRUE(ConnectIMates(session).empty());
    const auto first = Place(session, blockPath, {200, 5, 90});
    EXPECT_EQ(ConnectIMates(session, first), (std::vector<std::string>{"seat", "Side"})); // "Other" is of another kind.
    const auto box = session.GetBodyBoundingBox(first).value;
    EXPECT_NEAR(box.min.z, 13.0, 1e-3); // Both distances together
    EXPECT_NEAR(box.max.x, 50.0, 1e-3);

    // The places are taken, so a second block stays free.
    const auto second = Place(session, blockPath, {200, 5, 90});
    EXPECT_TRUE(ConnectIMates(session, second).empty());
    EXPECT_TRUE(ConnectIMates(session).empty());
}

TEST_F(AssemblyReuseTest, IMatesAreCheckedAndKeptInTheFile) {
    DocumentSession part;
    const auto body = AddBox(part, 10, 10, 10);
    const IMate good{"Top", ConstraintKind::Insert, part.ListEdges(body).front().id, 2.0, 30.0, true};
    EXPECT_FALSE(WriteIMates(part, {{"", ConstraintKind::Mate, Face(part, body, up)}}).ok);
    EXPECT_FALSE(WriteIMates(part, {{"A", ConstraintKind::Mate, Face(part, body, up)}, {"a", ConstraintKind::Mate, Face(part, body, down)}}).ok);
    EXPECT_FALSE(WriteIMates(part, {{"A", ConstraintKind::Mate, body + "/face/none"}}).ok);
    EXPECT_FALSE(WriteIMates(part, {{"A", ConstraintKind::ContactSet, Face(part, body, up)}}).ok);
    const IMate flat{"Top", ConstraintKind::Mate, Face(part, body, up), 2.0, 30.0, true};
    ASSERT_TRUE(WriteIMates(part, {flat}).ok);
    const auto loaded = LoadDocument(Save(part, "a.spark3d"));
    ASSERT_TRUE(loaded);
    ASSERT_EQ(ReadIMates(loaded.value.records), (std::vector<IMate>{flat}));
    EXPECT_TRUE(ReadIMates({{"imates", "[1, {\"name\": 5}, {\"name\": \"x\", \"item\": \"y\", \"kind\": 99}]"}}).empty());
    EXPECT_TRUE(ReadIMates({{"imates", "{"}}).empty());
    ASSERT_TRUE(WriteIMates(part, {}).ok);
    EXPECT_TRUE(ReadIMates(part).empty());
}

TEST_F(AssemblyReuseTest, APartFollowsTheDistanceBetweenOthers) {
    DocumentSession wall;
    AddBox(wall, 10, 50, 50);
    const auto wallPath = Save(wall, "wall.spark3d");
    DocumentSession bar;
    ASSERT_TRUE(bar.SetGlobalParameter("Length", "30").ok);
    FeatureNode f;
    f.type = FeatureType::Box;
    f.parameters = {{param::kDx, 30}, {param::kDy, 5}, {param::kDz, 5}};
    f.formulas = {{param::kDx, "Length"}};
    ASSERT_TRUE(bar.AddFeature(f).ok);
    const auto barPath = Save(bar, "bar.spark3d");

    DocumentSession session;
    const auto a = Place(session, wallPath, {}, true);
    const auto b = Place(session, wallPath, {110, 0, 0}, true);
    const auto middle = Place(session, barPath, {10, 0, 0}, true);
    const std::string barId = session.ListFeatures().back().id;
    const AdaptiveSize size{barId, "Length", AdaptiveMeasure::Distance, Face(session, a, right), Face(session, b, left), -2.0};
    EXPECT_FALSE(WriteAdaptiveSizes(session, {{barId, "Height", AdaptiveMeasure::Distance, size.firstItem, size.secondItem}}).ok);
    EXPECT_FALSE(WriteAdaptiveSizes(session, {{barId, "Length", AdaptiveMeasure::Distance, Face(session, middle, left), size.secondItem}}).ok);
    EXPECT_FALSE(WriteAdaptiveSizes(session, {{barId, "Length", AdaptiveMeasure::Diameter, size.firstItem}}).ok);
    EXPECT_FALSE(WriteAdaptiveSizes(session, {{barId, "Length", AdaptiveMeasure::Distance, size.firstItem, Face(session, b, up)}}).ok);
    EXPECT_FALSE(WriteAdaptiveSizes(session, {size, size}).ok);
    ASSERT_TRUE(WriteAdaptiveSizes(session, {size}).ok);
    EXPECT_EQ(ReadAdaptiveSizes(session), (std::vector<AdaptiveSize>{size}));

    const auto adapt = [&]() {
        const auto changes = ChangesToAdapt(session);
        ASSERT_EQ(changes.size(), 1U);
        const auto before = fs::last_write_time(barPath);
        const auto done = AdaptFile(changes.front(), library);
        ASSERT_TRUE(done) << done.error;
        fs::last_write_time(barPath, before + std::chrono::seconds(2)); // The clock of the file system can be slow.
        ASSERT_TRUE(session.ReloadComponents(library).ok);
        EXPECT_TRUE(ChangesToAdapt(session).empty());
    };
    adapt();
    EXPECT_NEAR(session.GetBodyVolume(middle).value, 98.0 * 25.0, 1e-6);

    auto moved = *session.GetFeature(session.ListFeatures()[1].id);
    moved.plane.origin.x = 60;
    ASSERT_TRUE(session.UpdateFeature(moved).ok);
    adapt();
    EXPECT_NEAR(session.GetBodyVolume(middle).value, 48.0 * 25.0, 1e-6);

    // A size that nobody can build leaves the file alone.
    const auto stamp = fs::last_write_time(barPath);
    EXPECT_FALSE(AdaptFile({ComponentFileName(barPath), {{"Length", "-5"}}}, library));
    EXPECT_EQ(fs::last_write_time(barPath), stamp);
}

TEST_F(AssemblyReuseTest, ACutGoesThroughSeveralPartsAndLeavesTheirFilesAlone) {
    DocumentSession plate;
    AddBox(plate, 50, 50, 10);
    const auto path = Save(plate, "plate.spark3d");
    DocumentSession session;
    const auto a = Place(session, path, {}, true);
    const auto b = Place(session, path, {0, 0, 10}, true);
    const auto c = Place(session, path, {100, 0, 0}, true);

    FeatureNode sketch;
    sketch.type = FeatureType::Sketch;
    sketch.targetBodyId = b;
    sketch.targetFaceId = Face(session, b, up);
    SketchData lines;
    lines.points = {{1, {25, 25}}};
    SketchCurve circle;
    circle.id = 2;
    circle.kind = spark3d::kernel::SketchCurveKind::Circle;
    circle.points = {1};
    circle.radius = 5.0;
    lines.curves = {circle};
    lines.nextId = 3;
    sketch.sketch = std::make_shared<const SketchData>(lines);
    const auto drawn = session.AddFeature(sketch);
    ASSERT_TRUE(drawn.ok) << drawn.error;

    FeatureNode cut;
    cut.type = FeatureType::CutParts;
    cut.targetBodyId = a;
    cut.toolBodyIds = {b, c};
    cut.referenceFeatureId = session.ListFeatures().back().id;
    cut.parameters = {{param::kSide, 0}, {param::kDistance, 0}};
    EXPECT_FALSE(session.AddFeature(cut).ok); // Upwards there is nothing.
    cut.parameters[param::kSide] = 1;
    const auto done = session.AddFeature(cut);
    ASSERT_TRUE(done.ok) << done.error;
    const double hole = std::numbers::pi * 25.0 * 10.0;
    EXPECT_NEAR(session.GetBodyVolume(a).value, 25000.0 - hole, 1e-3);
    EXPECT_NEAR(session.GetBodyVolume(b).value, 25000.0 - hole, 1e-3);
    EXPECT_NEAR(session.GetBodyVolume(c).value, 25000.0, 1e-6);
    ASSERT_TRUE(session.ValidateAll());

    // As deep as it is told
    auto shallow = session.ListFeatures().back();
    shallow.parameters[param::kDistance] = 15;
    ASSERT_TRUE(session.UpdateFeature(shallow).ok);
    EXPECT_NEAR(session.GetBodyVolume(a).value, 25000.0 - 0.5 * hole, 1e-3);

    const auto saved = Save(session, "assembly.spark3d");
    DocumentSession again;
    ASSERT_TRUE(again.LoadState(LoadDocument(saved).value).ok);
    EXPECT_NEAR(again.GetBodyVolume(a).value, 25000.0 - 0.5 * hole, 1e-3);
    DocumentSession part;
    ASSERT_TRUE(part.LoadState(LoadDocument(path).value).ok);
    EXPECT_NEAR(part.GetBodyVolume(part.ListBodies().front().id).value, 25000.0, 1e-6);
}

} // namespace
