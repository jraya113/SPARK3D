#include "spark3d/document/bill_of_materials.hpp"
#include "spark3d/document/body_materials.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/kernel/measure.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <numbers>
#include <string>

using namespace spark3d::document;
namespace fs = std::filesystem;

namespace {

std::string AddBox(DocumentSession& session, double dx, double dy, double dz, spark3d::kernel::Vec3 at = {}) {
    FeatureNode f;
    f.type = FeatureType::Box;
    f.origin = at;
    f.parameters = {{"dx", dx}, {"dy", dy}, {"dz", dz}};
    const auto result = session.AddFeature(f);
    EXPECT_TRUE(result.ok) << result.error;
    return result.affectedBodyIds.at(0);
}

double Density(const std::string& material) { return material == "Heavy" ? 10000.0 : 1000.0; }

} // namespace

TEST(BodyMaterialsTest, ABodyKeepsItsMaterialThroughUndoAndTheFile) {
    DocumentSession session;
    const auto a = AddBox(session, 10, 10, 10);
    const auto b = AddBox(session, 10, 10, 10, {20, 0, 0});
    EXPECT_TRUE(BodyMaterials(session).empty());
    const auto before = session.ContentId();
    ASSERT_TRUE(SetBodyMaterials(session, {b}, "Heavy").ok);
    EXPECT_EQ(BodyMaterials(session), (std::map<std::string, std::string>{{b, "Heavy"}}));
    EXPECT_NE(session.ContentId(), before);

    DocumentSession copy;
    ASSERT_TRUE(copy.LoadState(session.ExportState()).ok);
    EXPECT_EQ(BodyMaterials(copy).at(b), "Heavy");

    ASSERT_TRUE(SetBodyMaterials(session, {a, b}, "").ok);
    EXPECT_TRUE(BodyMaterials(session).empty());
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(BodyMaterials(session).size(), 1u);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(session.ContentId(), before);
}

TEST(BodyMaterialsTest, RecordsOfADocumentThatIsNotOpenYet) {
    std::map<std::string, std::string> records;
    SetBodyMaterials(records, {});
    EXPECT_TRUE(records.empty());
    SetBodyMaterials(records, {{"body_1", "Heavy"}});
    SetBodyMaterials(records, {{"body_2", "Light"}});
    EXPECT_EQ(BodyMaterials(records), (std::map<std::string, std::string>{{"body_1", "Heavy"}, {"body_2", "Light"}}));
}

TEST(BodyMaterialsTest, ADamagedRecordIsIgnored) {
    for (const char* text : {"", "x", "[1]", R"({"a": 1, "b": ""})"}) {
        EXPECT_TRUE(BodyMaterials({{"bodyMaterials", text}}).empty()) << text;
    }
}

TEST(BodyMaterialsTest, TheBillOfMaterialsWeighsEachBodyInItsMaterial) {
    DocumentSession session;
    AddBox(session, 10, 10, 10);
    const auto heavy = AddBox(session, 10, 10, 10, {20, 0, 0});
    ASSERT_TRUE(SetBodyMaterials(session, {heavy}, "Heavy").ok);
    const auto density = [](const std::string& material, const auto*) { return Density(material); };
    const auto lines = BillOfMaterials(session, "Light", "Plain", density);
    ASSERT_EQ(lines.size(), 2u); // Not the same part, although the size is
    EXPECT_NEAR(lines[0].massKg, 0.001, 1e-9);
    EXPECT_EQ(lines[1].material, "Heavy");
    EXPECT_NEAR(lines[1].massKg, 0.01, 1e-9);
}

TEST(BodyMaterialsTest, APlacedPartHasTheMassOfItsFile) {
    const auto folder = fs::temp_directory_path() / "spark3d_body_materials";
    fs::create_directories(folder);
    DocumentSession part;
    AddBox(part, 10, 10, 10);
    const auto heavy = AddBox(part, 10, 10, 20, {20, 0, 0});
    ASSERT_TRUE(SetBodyMaterials(part, {heavy}, "Heavy").ok);
    auto state = part.ExportState();
    state.properties["material"] = "Light";
    ASSERT_TRUE(SaveDocument(state, folder / "part.spark3d").ok);

    ComponentLibrary library;
    DocumentSession session;
    FeatureNode f;
    f.type = FeatureType::Component;
    f.componentFile = ComponentFileName(folder / "part.spark3d");
    f.component = library.Load(f.componentFile);
    const auto placed = session.AddFeature(f);
    ASSERT_TRUE(placed.ok) << placed.error;
    const auto lines = BillOfMaterials(session, "Light", "Plain", [](const std::string& material, const auto*) { return Density(material); });
    ASSERT_EQ(lines.size(), 1u);
    EXPECT_NEAR(lines[0].massKg, 0.001 + 0.02, 1e-9);
    EXPECT_EQ(lines[0].material, "Light; Heavy");
    EXPECT_NE(SetBodyMaterials(session, {placed.affectedBodyIds.at(0)}, "Heavy").error.find("placed part"), std::string::npos);
    fs::remove_all(folder);
}

TEST(MassTest, ABoxHasTheMomentsOfTheFormula) {
    DocumentSession session;
    const auto box = AddBox(session, 30, 20, 10, {100, 0, 0});
    const auto mass = MassOf(session, {box}, [](const std::string&) { return 1000.0; });
    ASSERT_TRUE(mass) << mass.error;
    const auto& m = mass.value;
    EXPECT_NEAR(m.kg, 0.006, 1e-9);
    EXPECT_NEAR(m.volume, 6000, 1e-6);
    EXPECT_NEAR(m.area, 2200, 1e-6);
    EXPECT_NEAR(m.center.x, 115, 1e-6);
    EXPECT_NEAR(m.center.y, 10, 1e-6);
    EXPECT_NEAR(m.center.z, 5, 1e-6);
    EXPECT_NEAR(m.inertia[0], 0.006 * (400 + 100) / 12, 1e-6);
    EXPECT_NEAR(m.inertia[1], 0.006 * (900 + 100) / 12, 1e-6);
    EXPECT_NEAR(m.inertia[2], 0.006 * (900 + 400) / 12, 1e-6);
    EXPECT_NEAR(m.principal[0], m.inertia[0], 1e-6);
    EXPECT_NEAR(m.principal[2], m.inertia[2], 1e-6);
}

TEST(MassTest, SeveralBodiesCountWithTheirOwnDensity) {
    DocumentSession session;
    const auto light = AddBox(session, 10, 10, 10, {-5, -5, -5});
    const auto heavy = AddBox(session, 10, 10, 10, {28, 28, -5}); // Its center is at 33, 33, 0.
    const auto mass = MassOf(session, {light, heavy}, [&](const std::string& body) { return body == heavy ? 2000.0 : 1000.0; });
    ASSERT_TRUE(mass) << mass.error;
    const auto& m = mass.value;
    EXPECT_NEAR(m.kg, 0.003, 1e-9);
    EXPECT_NEAR(m.center.x, 22, 1e-6);
    // Along the line between the centers there is only the moment of the two boxes themselves.
    const double own = 0.003 * 200.0 / 12.0;
    const double apart = 0.001 * 0.002 / 0.003 * 2.0 * 33.0 * 33.0;
    EXPECT_NEAR(m.principal[0], own, 1e-6);
    EXPECT_NEAR(m.principal[1], own + apart, 1e-6);
    EXPECT_NEAR(m.principal[2], own + apart, 1e-6);
    EXPECT_NEAR(m.inertia[0], own + apart / 2.0, 1e-6);
    EXPECT_FALSE(MassOf(session, {}, [](const std::string&) { return 1.0; }));
}
