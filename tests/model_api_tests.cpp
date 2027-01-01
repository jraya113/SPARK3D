// The commands that scripts and AI assistants use to work on a document.
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/services/automation/model_api.hpp"
#include "spark3d/sketch/sketch_editor.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>
#include <vector>

namespace {

using nlohmann::json;
using namespace spark3d::document;
using spark3d::services::automation::ModelApi;

class ModelApiTest : public ::testing::Test {
protected:
    ModelApiTest() { session.SetSketchSolver(spark3d::sketch::SolveConstraints); }

    json Do(const std::string& command, const json& arguments = json::object()) {
        const auto result = api.Call(command, arguments.dump());
        EXPECT_TRUE(result.ok) << command << ": " << result.error;
        return result.ok ? json::parse(result.value) : json();
    }
    std::string Fails(const std::string& command, const json& arguments) {
        const auto result = api.Call(command, arguments.dump());
        EXPECT_FALSE(result.ok) << result.value;
        return result.error;
    }
    double Volume(const std::string& body = "body_1") const { return session.GetBodyVolume(body).value; }

    DocumentSession session;
    ModelApi api{session};
};

} // namespace

TEST_F(ModelApiTest, BuildsAPartWithSketchesFormulasAndHoles) {
    Do("set_parameters", {{"values", {{"width", 60}, {"depth", "width / 2"}}}});
    Do("add_feature", {{"type", "Sketch"}, {"name", "Outline"}, {"plane", "XY"}, {"shapes", {{{"kind", "rectangle"}, {"center", {0, 0}}, {"width", "width"}, {"height", "depth"}}}}});
    const auto plate = Do("add_feature", {{"type", "ExtrudeSketch"}, {"sketch", "Outline"}, {"distance", 5}});
    ASSERT_EQ(plate["body"], "body_1");
    EXPECT_NEAR(Volume(), 60.0 * 30.0 * 5.0, 1e-3);
    Do("add_feature", {{"type", "Hole"}, {"face", "top"}, {"diameter", "depth / 3"}, {"throughAll", true}});
    const double hole = std::numbers::pi * 25.0 * 5.0;
    EXPECT_NEAR(Volume(), 9000.0 - hole, 1e-3);
    Do("set_parameters", {{"values", {{"width", 90}}}});
    EXPECT_NEAR(Volume(), 90.0 * 45.0 * 5.0 - std::numbers::pi * 7.5 * 7.5 * 5.0, 1e-3);
    const auto box = Do("list_bodies")[0]["box"];
    EXPECT_NEAR(box["min"][0].get<double>(), -45.0, 1e-4) << "the center stays";
    EXPECT_NEAR(box["max"][1].get<double>(), 22.5, 1e-4);

    const auto faces = Do("list_faces");
    int round = 0;
    for (const auto& face : faces) {
        if (face["kind"] == "cylinder") {
            ++round;
            EXPECT_NEAR(face["radius"].get<double>(), 7.5, 1e-6);
        }
    }
    EXPECT_EQ(round, 1);
}

TEST_F(ModelApiTest, ChangesSuppressesAndRemovesFeatures) {
    Do("add_feature", {{"type", "box"}, {"name", "Block"}, {"dx", 10}, {"dy", 10}, {"dz", 10}});
    Do("add_feature", {{"type", "PushPullFace"}, {"face", "right"}, {"offset", 5}, {"name", "Longer"}});
    EXPECT_NEAR(Volume(), 1500.0, 1e-6);
    EXPECT_EQ(Do("add_feature", {{"type", "WorkPlane"}})["name"], "WorkPlane1");
    Do("change_feature", {{"feature", "Block"}, {"dz", 20}});
    EXPECT_NEAR(Volume(), 3000.0, 1e-6);
    Do("suppress_feature", {{"feature", "Longer"}});
    EXPECT_NEAR(Volume(), 2000.0, 1e-6);
    Do("undo");
    EXPECT_NEAR(Volume(), 3000.0, 1e-6);
    EXPECT_FALSE(Fails("remove_feature", {{"feature", "Block"}}).empty());
    Do("remove_feature", {{"feature", "WorkPlane1"}});
    Do("remove_feature", {{"feature", "Block"}, {"withDependents", true}});
    EXPECT_TRUE(Do("list_features").empty());
}

TEST_F(ModelApiTest, SaysWhatIsWrong) {
    EXPECT_NE(Fails("add_feature", {{"type", "Bix"}}).find("ExtrudeSketch"), std::string::npos) << "lists the kinds";
    EXPECT_NE(Fails("add_feature", {{"type", "Box"}, {"dw", 3}}).find("dx, dy, dz"), std::string::npos);
    EXPECT_NE(Fails("add_feature", {{"type", "Box"}, {"dx", "wide +"}}).find("dx"), std::string::npos);
    EXPECT_NE(Fails("add_feature", {{"type", "Fillet"}, {"radius", 1}}).find("no body yet"), std::string::npos);
    EXPECT_NE(Fails("add_feature", {{"type", "Sketch"}, {"shapes", {{{"kind", "blob"}}}}}).find("rectangle"), std::string::npos);
    EXPECT_NE(Fails("add_feature", {{"type", "Sketch"}, {"shapes", {{{"kind", "circle"}, {"center", {0}}, {"diameter", 1}}}}}).find("two numbers"), std::string::npos);
    Do("add_feature", {{"type", "Box"}, {"dx", 10}, {"dy", 10}, {"dz", 10}});
    EXPECT_NE(Fails("add_feature", {{"type", "Hole"}, {"face", "top"}, {"kind", "Square"}}).find("Countersink"), std::string::npos);
    EXPECT_NE(Fails("list_faces", {{"body", "nothing"}}).find("nothing"), std::string::npos);
    EXPECT_FALSE(api.Call("format_disk", "{}").ok);
    EXPECT_FALSE(api.Call("list_bodies", "[1").ok);
    EXPECT_FALSE(api.Call("list_bodies", "[]").ok);
    EXPECT_EQ(session.ListFeatures().size(), 1u);
}

TEST_F(ModelApiTest, EveryShapeOfASketchClosesAProfile) {
    const auto areaOf = [&](const json& shapes) {
        const auto sketch = Do("add_feature", {{"type", "Sketch"}, {"shapes", shapes}});
        const auto body = Do("add_feature", {{"type", "ExtrudeSketch"}, {"sketch", sketch["feature"]}, {"distance", 1}});
        return body.contains("body") ? Volume(body["body"]) : -1.0;
    };
    const double pi = std::numbers::pi;
    EXPECT_NEAR(areaOf({{{"kind", "rectangle"}, {"corner", {5, 5}}, {"width", 4}, {"height", 3}}}), 12.0, 1e-6);
    EXPECT_NEAR(areaOf({{{"kind", "circle"}, {"center", {0, 0}}, {"radius", 2}}}), 4.0 * pi, 1e-6);
    EXPECT_NEAR(areaOf({{{"kind", "polyline"}, {"points", {{0, 0}, {4, 0}, {0, 3}}}, {"closed", true}}}), 6.0, 1e-6);
    EXPECT_NEAR(areaOf({{{"kind", "slot"}, {"from", {0, 0}}, {"to", {10, 0}}, {"width", 4}}}), 40.0 + 4.0 * pi, 1e-5);
    EXPECT_NEAR(areaOf({{{"kind", "polygon"}, {"center", {0, 0}}, {"corner", {2, 0}}, {"sides", 4}}}), 8.0, 1e-5);
    EXPECT_NEAR(areaOf({{{"kind", "ellipse"}, {"center", {0, 0}}, {"to", {3, 0}}, {"other", 2}}}), 6.0 * pi, 1e-3);
    EXPECT_NEAR(areaOf({{{"kind", "line"}, {"from", {-2, 0}}, {"to", {2, 0}}}, {{"kind", "arc"}, {"center", {0, 0}}, {"from", {2, 0}}, {"to", {-2, 0}}}}), 2.0 * pi, 1e-6);
}

TEST_F(ModelApiTest, PlacesCanBeGivenInSpace) {
    Do("add_feature", {{"type", "Box"}, {"dx", 40}, {"dy", 20}, {"dz", 10}});
    Do("add_feature", {{"type", "Hole"}, {"face", "front"}, {"at", {5, 0, 4}}, {"diameter", 2}, {"depth", 3}});
    const auto sketch = Do("add_feature", {{"type", "Sketch"}, {"face", "right"}, {"shapes", {{{"kind", "circle"}, {"center", {40, 15, 6}}, {"diameter", 3}}}}});
    EXPECT_NEAR(sketch["frame"]["normal"][0].get<double>(), 1.0, 1e-9);
    Do("add_feature", {{"type", "ExtrudeSketch"}, {"sketch", sketch["feature"]}, {"distance", 2}, {"body", "body_1"}});
    std::vector<std::pair<double, json>> centers;
    for (const auto& edge : Do("list_edges")) {
        if (edge["kind"] == "circle") {
            centers.emplace_back(edge["radius"].get<double>(), edge["center"]);
        }
    }
    const auto has = [&](double radius, double x, double y, double z) {
        return std::any_of(centers.begin(), centers.end(), [&](const auto& c) {
            return std::abs(c.first - radius) < 1e-6 && std::abs(c.second[0].template get<double>() - x) < 1e-6 &&
                   std::abs(c.second[1].template get<double>() - y) < 1e-6 && std::abs(c.second[2].template get<double>() - z) < 1e-6;
        });
    };
    EXPECT_TRUE(has(1.0, 5, 0, 4));
    EXPECT_TRUE(has(1.5, 42, 15, 6));
    EXPECT_NE(Fails("add_feature", {{"type", "Hole"}, {"at", {0, 0, 0}}}).find("flat face"), std::string::npos);
}

TEST_F(ModelApiTest, APlaceInSpaceMovesAHoleOfAnOlderDocument) {
    Do("add_feature", {{"type", "Box"}, {"dx", 80}, {"dy", 50}, {"dz", 8}});
    Do("add_feature", {{"type", "Hole"}, {"face", "top"}, {"at", {20, 25, 8}}, {"diameter", 9}, {"throughAll", true}});
    Do("add_feature", {{"type", "Hole"}, {"name", "Second"}, {"face", "top"}, {"at", {60, 25, 8}}, {"diameter", 5}, {"throughAll", true}});
    const auto placeOfSecond = [&]() {
        for (const auto& edge : Do("list_edges")) {
            if (edge["kind"] == "circle" && std::abs(edge["radius"].get<double>() - 2.5) < 1e-6) {
                return edge["center"][0].get<double>();
            }
        }
        return 0.0;
    };
    EXPECT_NEAR(placeOfSecond(), 60.0, 1e-6);

    auto old = session.ListFeatures().back();
    old.placedFromArea = true;
    ASSERT_TRUE(session.UpdateFeature(old).ok);
    EXPECT_GT(std::abs(placeOfSecond() - 60.0), 0.1);
    Do("change_feature", {{"feature", "Second"}, {"at", {55, 25, 8}}});
    EXPECT_NEAR(placeOfSecond(), 55.0, 1e-6);
    EXPECT_FALSE(session.ListFeatures().back().placedFromArea);
}

TEST_F(ModelApiTest, BendsSheetMetal) {
    Do("add_feature", {{"type", "Sketch"}, {"name", "Outline"}, {"plane", "XY"}, {"shapes", {{{"kind", "rectangle"}, {"center", {0, 0}}, {"width", 60}, {"height", 40}}}}});
    Do("add_feature", {{"type", "SheetMetalFace"}, {"sketch", "Outline"}, {"thickness", 2}});
    EXPECT_NEAR(Volume(), 60.0 * 40.0 * 2.0, 1e-3);
    std::string edge;
    for (const auto& e : Do("list_edges")) {
        if (e["length"].get<double>() > 59.0 && e["middle"][1].get<double>() > 19.0 && e["middle"][2].get<double>() > 1.0) {
            edge = e["id"].get<std::string>();
        }
    }
    ASSERT_FALSE(edge.empty());
    Do("add_feature", {{"type", "SheetMetalFlange"}, {"edges", {edge}}, {"length", 20}, {"angleDeg", 90}, {"position", "MaterialInside"}, {"extent", "Full"}});
    EXPECT_GT(Volume(), 60.0 * 40.0 * 2.0 + 60.0 * 10.0 * 2.0);
    EXPECT_NEAR(Do("list_bodies")[0]["box"]["max"][1].get<double>(), 20.0, 1e-4) << "the outer side of the flange lies where the edge was";
}

TEST_F(ModelApiTest, DescribesEveryKindOfFeature) {
    const auto types = Do("list_feature_types");
    ASSERT_EQ(types.size(), FeatureTypes().size());
    for (std::size_t i = 0; i < types.size(); ++i) {
        EXPECT_EQ(types[i]["type"], FeatureTypeName(FeatureTypes()[i])) << "same order as the enumeration";
        EXPECT_FALSE(types[i]["does"].get<std::string>().empty());
    }
    for (const auto& command : ModelApi::Commands()) {
        EXPECT_EQ(json::parse(command.schema)["type"], "object") << command.name;
    }
}

TEST_F(ModelApiTest, AddsGeneratedPartsAndFrames) {
    Do("add_feature", {{"type", "GearPair"}, {"kind", "Bevel"}, {"make", "First"}, {"width", 10}, {"teeth", 20}, {"teeth2", 30}, {"keyway", false}});
    Do("add_feature", {{"type", "Bearing"}, {"kind", "Ball62"}, {"bore", 20}, {"origin", {200, 0, 0}}});
    Do("add_feature", {{"type", "Sketch"}, {"name", "Lines"}, {"plane", "XY"}, {"shapes", {{{"kind", "line"}, {"from", {0, 500}}, {"to", {1000, 500}}}}}});
    Do("add_feature", {{"type", "Frame"}, {"kind", "Square tube"}, {"size", 2}, {"corner", "FirstRuns"}, {"references", {"Lines"}}});
    Do("add_feature", {{"type", "Pipe"}, {"kind", "EN10220"}, {"size", 1}, {"flanges", true}, {"references", {"Lines"}}});
    const auto features = Do("list_features");
    ASSERT_EQ(features.size(), 5U);
    EXPECT_EQ(features[0].value("kind", ""), "Bevel");
    EXPECT_EQ(features[0].value("make", ""), "First");
    EXPECT_FALSE(features[0].value("keyway", true));
    EXPECT_EQ(features[1].value("kind", ""), "Ball62");
    EXPECT_EQ(features[3].value("kind", ""), "Square tube");
    EXPECT_EQ(features[3].value("corner", ""), "FirstRuns");
    EXPECT_EQ(features[4].value("kind", ""), "EN10220");
    EXPECT_TRUE(features[4].value("flanges", false));
    EXPECT_EQ(Do("list_bodies").size(), 6U) << "gear, bearing, member, and a pipe with two flanges";
    Do("add_feature", {{"type", "Box"}, {"name", "Block"}, {"dx", 20}, {"dy", 20}, {"dz", 10}, {"origin", {0, -200, 0}}});
    Do("add_feature", {{"type", "MoldSplit"}, {"body", "Block"}, {"wallsToCore", true}, {"axis", "Z"}});
    EXPECT_TRUE(Do("list_features")[6].value("wallsToCore", false));
    EXPECT_EQ(Do("list_bodies").size(), 9U) << "the block and the two halves around it";
    Do("add_feature", {{"type", "Track"}, {"kind", "Chevron"}, {"make", "OnlyLink"}, {"pitch", 14}, {"origin", {0, -400, 0}}});
    EXPECT_EQ(Do("list_features")[7].value("kind", ""), "Chevron");
    EXPECT_EQ(Do("list_features")[7].value("make", ""), "OnlyLink");
    EXPECT_NE(Fails("add_feature", {{"type", "Spring"}, {"kind", "Leaf"}}).find("Torsion"), std::string::npos);
}

TEST_F(ModelApiTest, MakesPipesWithFittings) {
    Do("add_feature", {{"type", "Sketch"}, {"name", "Way"}, {"plane", "XY"}, {"shapes", {{{"kind", "line"}, {"from", {0, 0}}, {"to", {900, 0}}}, {{"kind", "line"}, {"from", {400, 0}}, {"to", {400, 300}}}}}});
    Do("add_feature", {{"type", "Pipe"}, {"kind", "EN10220"}, {"size", 5}, {"branchSize", 5}, {"tees", true}, {"pipeEnd", "Caps"}, {"slope", 1}, {"references", {"Way"}}});
    const auto features = Do("list_features");
    EXPECT_EQ(features[1].value("pipeEnd", ""), "Caps");
    EXPECT_TRUE(features[1].value("tees", false));
    EXPECT_EQ(Do("list_bodies").size(), 7U) << "three pipes, a tee and three caps";
}

TEST_F(ModelApiTest, MakesAMoldWithCoolingAndPins) {
    Do("add_feature", {{"type", "Box"}, {"dx", 60}, {"dy", 40}, {"dz", 30}});
    const auto cavity = Do("add_feature", {{"type", "MoldSplit"}, {"body", "body_1"}, {"axis", "Z"}, {"countX", 2}, {"columnGap", 30}})["body"].get<std::string>();
    Do("add_feature", {{"type", "MoldCooling"}, {"body", cavity + ".core"}, {"axis", "Z"}, {"axis2", "X"}, {"count", 2}, {"fitting", "G1/4"}});
    Do("add_feature", {{"type", "EjectorPins"}, {"body", cavity + ".core"}, {"toolBody", cavity}, {"axis", "Z"}, {"count", 4}, {"diameter", 6}, {"behind", 90}});
    EXPECT_EQ(Do("list_bodies").size(), 7U) << "the part, two halves and four pins";
    const auto pins = Do("list_features").back()["id"].get<std::string>();
    Do("add_feature", {{"type", "MoldBase"}, {"body", cavity + ".core"}, {"toolBody", cavity}, {"reference", pins}, {"axis", "Z"}});
    EXPECT_EQ(Do("list_bodies").size(), 41U) << "34 parts of the base";
}

TEST_F(ModelApiTest, Measures) {
    Do("add_feature", {{"type", "Box"}, {"dx", 10}, {"dy", 20}, {"dz", 30}});
    EXPECT_NEAR(Do("measure", {{"item", "body_1"}})["volume"].get<double>(), 6000.0, 1e-6);
    Do("add_feature", {{"type", "Box"}, {"dx", 1}, {"dy", 1}, {"dz", 1}, {"origin", {15, 0, 0}}});
    EXPECT_NEAR(Do("measure", {{"item", "body_1"}, {"to", "body_2"}})["distance"].get<double>(), 5.0, 1e-9);
    EXPECT_FALSE(Fails("measure", {{"item", "body_1/face/99"}}).empty());
}

TEST_F(ModelApiTest, ComparesTwoBodiesAndCutsThroughOne) {
    Do("add_feature", {{"type", "Box"}, {"name", "Original"}, {"dx", 10}, {"dy", 20}, {"dz", 30}});
    Do("add_feature", {{"type", "Box"}, {"name", "Rebuilt"}, {"dx", 10}, {"dy", 20}, {"dz", 30}});
    EXPECT_EQ(Do("compare", {{"original", "Original"}, {"rebuilt", "Rebuilt"}})["match"], 1.0);
    Do("add_feature", {{"type", "Hole"}, {"body", "Rebuilt"}, {"face", "top"}, {"diameter", 4}, {"throughAll", true}});
    const auto result = Do("compare", {{"original", "Original"}, {"rebuilt", "Rebuilt"}});
    EXPECT_EQ(result["missing"]["regions"], 1);
    EXPECT_EQ(result["extra"]["regions"], 0);
    EXPECT_NEAR(result["missing"]["largest"][0]["box"]["size"][2].get<double>(), 30.0, 1e-3);
    EXPECT_FALSE(Fails("compare", {{"original", "Original"}, {"rebuilt", "Original"}}).empty());

    const auto cut = Do("cross_section", {{"body", "Rebuilt"}, {"plane", "XY"}, {"offset", 5}});
    EXPECT_NEAR(cut["area"].get<double>(), 200.0 - 4.0 * std::numbers::pi, 1e-6);
    EXPECT_TRUE(std::any_of(cut["edges"].begin(), cut["edges"].end(), [](const auto& e) { return e["kind"] == "circle" && e["radius"] == 2.0; }));
    const auto slanted = Do("cross_section", {{"body", "Original"}, {"normal", {1, 1, 0}}, {"origin", {5, 5, 0}}});
    EXPECT_NEAR(slanted["area"].get<double>(), 10.0 * std::sqrt(2.0) * 30.0, 1e-6);
    EXPECT_FALSE(Fails("cross_section", {{"body", "Original"}, {"plane", "XY"}, {"offset", 99}}).empty());
    EXPECT_FALSE(Fails("cross_section", {{"body", "Original"}}).empty());
}

TEST_F(ModelApiTest, APipeConnectsPlacesOnTwoBodies) {
    Do("add_feature", {{"type", "Box"}, {"name", "First"}, {"dx", 50}, {"dy", 50}, {"dz", 50}});
    Do("add_feature", {{"type", "Box"}, {"name", "Second"}, {"dx", 50}, {"dy", 50}, {"dz", 50}, {"origin", {300, 200, 100}}});
    Do("add_feature", {{"type", "Pipe"}, {"faces", {"body_1/right", "body_2/left"}}, {"outerDiameter", 10}, {"radius", 20}});
    ASSERT_EQ(session.ListBodies().size(), 3U);
    const auto bounds = session.ListBodies()[2].bounds;
    EXPECT_NEAR(bounds.min.x, 50.0, 1e-3);
    EXPECT_NEAR(bounds.max.x, 300.0, 1e-3);
    EXPECT_NE(Fails("add_feature", {{"type", "Pipe"}, {"faces", {"right", "left"}}}).find("body"), std::string::npos);
}

TEST_F(ModelApiTest, AHarnessTakesItsPinsAsAList) {
    Do("add_feature", {{"type", "Sketch"}, {"name", "Way"}, {"plane", "XY"}, {"shapes", {{{"kind", "line"}, {"from", {0, 0}}, {"to", {300, 0}}}}}});
    const json wires = {{{"from", "J1"}, {"fromPin", "2"}, {"to", "J2"}, {"toPin", "A"}, {"area", 0.75}, {"color", "red"}}};
    Do("add_feature", {{"type", "Harness"}, {"name", "Cable"}, {"references", {"Way"}},
                       {"harness", {{"connectors", {{{"name", "J1"}, {"kind", "twoRows"}, {"pins", "1-4"}}, {{"name", "J2"}}}}, {"wires", wires}}}});
    const auto plan = Do("list_features")[1]["harness"];
    EXPECT_EQ(plan["connectors"][0]["pins"].size(), 4U);
    EXPECT_EQ(plan["connectors"][1]["pins"], json({"A"})) << "those that the wires use";
    EXPECT_EQ(plan["connectors"][1]["end"], 1);
    EXPECT_EQ(plan["wires"][0]["name"], "W1");
    EXPECT_EQ(session.ListBodies()[1].name, "J1 Connector 2 x 2, 2.54 mm");
    EXPECT_NE(Fails("change_feature", {{"feature", "Cable"}, {"harness", {{"connectors", json::array()}, {"wires", wires}}}}).find("no connector J1"), std::string::npos);
    Do("change_feature", {{"feature", "Cable"}, {"harness", nullptr}});
    EXPECT_FALSE(Do("list_features")[1].contains("harness"));
}

TEST_F(ModelApiTest, ACopyThatWasChangedIsTakenOverInOneStep) {
    Do("add_feature", {{"type", "Box"}, {"dx", 10}, {"dy", 10}, {"dz", 10}});
    const auto before = session.ContentId();
    const auto copy = session.Copy();
    ModelApi other(*copy);
    ASSERT_TRUE(other.Call("add_feature", R"({"type":"Shell","faces":["top"],"thickness":-1})").ok);
    ASSERT_TRUE(other.Call("set_parameters", R"({"values":{"a":1}})").ok);
    EXPECT_NEAR(Volume(), 1000.0, 1e-6) << "this document has not changed yet";
    ASSERT_TRUE(session.Adopt("Script", *copy).ok);
    EXPECT_NEAR(Volume(), 1000.0 - 8.0 * 8.0 * 9.0, 1e-6);
    EXPECT_EQ(session.ListGlobalParameters().size(), 1u);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(session.ContentId(), before);
    EXPECT_NEAR(Volume(), 1000.0, 1e-6);
    ASSERT_TRUE(session.Redo().ok);
    EXPECT_EQ(session.ListFeatures().size(), 2u);
    EXPECT_FALSE(session.Adopt("Script", session).ok);
}

TEST_F(ModelApiTest, AFormIsGivenByItsPoints) {
    const json cage = {{"points", {{0, 0, 0}, {20, 0, 0}, {20, 20, 0}, {0, 20, 0}, {0, 0, 20}, {20, 0, 20}, {20, 20, 20}, {0, 20, 20}}},
                       {"faces", {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}}}};
    Do("add_feature", {{"type", "Freeform"}, {"cage", cage}});
    const double smooth = Volume();
    EXPECT_GT(smooth, 1000.0);
    EXPECT_LT(smooth, 8000.0) << "it lies inside of its points";

    auto sharp = cage;
    sharp["creases"] = {{4, 5}, {5, 6}, {6, 7}, {4, 7}};
    Do("change_feature", {{"feature", session.ListFeatures().front().id}, {"cage", sharp}});
    EXPECT_GT(Volume(), smooth * 1.1);

    auto damaged = cage;
    damaged["faces"].erase(0);
    damaged["faces"][0] = {4, 5, 99};
    Fails("add_feature", {{"type", "Freeform"}, {"cage", damaged}});
    Fails("add_feature", {{"type", "Freeform"}, {"cage", "round"}});
    Fails("add_feature", {{"type", "Freeform"}});
}

// An AI drills a row of holes this way.
TEST_F(ModelApiTest, HolesGoWhereTheSketchHasPoints) {
    Do("add_feature", {{"type", "Box"}, {"dx", 40}, {"dy", 20}, {"dz", 5}});
    const auto full = session.ListBodies().front().volume;
    Do("add_feature", {{"type", "Sketch"}, {"name", "Places"}, {"plane", "XY"}, {"offset", 5},
                       {"shapes", {{{"kind", "point"}, {"at", {10, 10}}}, {{"kind", "point"}, {"at", {30, 10}}}}}});
    Do("add_feature", {{"type", "Hole"}, {"face", "top"}, {"sketch", "Places"}, {"diameter", 6}, {"throughAll", true}});
    EXPECT_NEAR(session.ListBodies().front().volume, full - 2.0 * 3.14159265 * 9.0 * 5.0, 1e-3);
}

TEST_F(ModelApiTest, AFaceIsBentByMovingPoints) {
    Do("add_feature", {{"type", "Box"}, {"dx", 60}, {"dy", 40}, {"dz", 10}});
    const json bend{{"type", "ControlPoints"}, {"face", "top"}, {"borders", "InPlace"}, {"moves", {{2, 2, 0, 0, 6}, {3, 3, 0, 0, 6}}}};
    Do("add_feature", bend);
    EXPECT_GT(Volume(), 24000.0 + 500.0);
    auto wrong = bend;
    wrong["face"] = "bottom";
    wrong["moves"] = json::array({json::array({2, 2, 6})});
    const auto problem = Fails("add_feature", wrong);
    EXPECT_NE(problem.find("[row, column, x, y, z]"), std::string::npos) << problem;
    wrong["moves"] = json::array({json::array({2, 200, 0, 0, 6})});
    Fails("add_feature", wrong);
    const auto features = Do("list_features");
    EXPECT_EQ(features.back()["moves"], bend["moves"]);
}
