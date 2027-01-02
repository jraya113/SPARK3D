// What the commands for scripts and AI programs say about unclear requests, and how they name places on a part.
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/services/automation/model_api.hpp"
#include "spark3d/sketch/sketch_editor.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <cmath>
#include <filesystem>
#include <map>
#include <numbers>
#include <string>

namespace {

using nlohmann::json;
using namespace spark3d::document;
using spark3d::services::automation::ModelApi;

class ModelRequestsTest : public ::testing::Test {
protected:
    ModelRequestsTest() { session.SetSketchSolver(spark3d::sketch::SolveConstraints); }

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
    void AddBox(const char* name, double x = 0.0) {
        Do("add_feature", {{"type", "Box"}, {"name", name}, {"dx", 40}, {"dy", 20}, {"dz", 10}, {"origin", {x, 0, 0}}});
    }
    static bool Says(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

    /// The cubes One, which is grounded, and Two, in the same place.
    void PlaceTwoParts() {
        // Only parts from a file can move.
        const auto path = std::filesystem::temp_directory_path() / "spark3d_joint_request.spark3d";
        {
            DocumentSession part;
            FeatureNode box;
            box.type = FeatureType::Box;
            box.parameters = {{param::kDx, 20.0}, {param::kDy, 20.0}, {param::kDz, 20.0}};
            EXPECT_TRUE(part.AddFeature(box).ok);
            EXPECT_TRUE(SaveDocument(part.ExportState(), path).ok);
        }
        ComponentLibrary library;
        for (const char* name : {"One", "Two"}) {
            FeatureNode placed;
            placed.type = FeatureType::Component;
            placed.name = name;
            placed.componentFile = ComponentFileName(path);
            placed.component = library.Load(placed.componentFile);
            placed.parameters[param::kGrounded] = std::string(name) == "One" ? 1.0 : 0.0;
            EXPECT_TRUE(session.AddFeature(placed).ok);
        }
        std::filesystem::remove(path);
    }

    DocumentSession session;
    ModelApi api{session};
};

TEST_F(ModelRequestsTest, AConstraintIsAnsweredWithItsOwnId) {
    AddBox("One");
    AddBox("Two", 100.0);
    const auto joint = Do("add_feature", {{"type", "Constraint"}, {"name", "Hinge"}, {"kind", "Rotational"}, {"body", "Two"}, {"face", "left"}, {"toolBody", "One"}, {"toolFace", "right"}, {"asBuilt", true}});
    EXPECT_EQ(joint["name"], "Hinge");
    EXPECT_EQ(joint["feature"], session.ListFeatures().back().id);
}

TEST_F(ModelRequestsTest, AJointStaysWhereARequestTurnsIt) {
    PlaceTwoParts();
    Do("add_feature", {{"type", "Constraint"}, {"name", "Hinge"}, {"kind", "Rotational"}, {"body", "Two"}, {"face", "left"}, {"toolBody", "One"}, {"toolFace", "right"}, {"angleDeg", 0}});
    const auto held = [&]() { const auto& sizes = session.ListFeatures().back().parameters; return sizes.contains("driven") && sizes.at("driven") != 0.0; };
    EXPECT_FALSE(held()) << "0 is where it is anyway";
    const auto turned = Do("change_feature", {{"feature", "Hinge"}, {"angleDeg", 30}});
    EXPECT_TRUE(held());
    ASSERT_TRUE(turned.contains("notes"));
    EXPECT_TRUE(Says(turned["notes"].back(), "driven: false"));
    EXPECT_FALSE(Do("change_feature", {{"feature", "Hinge"}, {"angleDeg", 40}}).contains("notes")) << "said once";
    Do("change_feature", {{"feature", "Hinge"}, {"angleDeg", 50}, {"driven", false}});
    EXPECT_FALSE(held()) << "what the request says counts";
}

TEST_F(ModelRequestsTest, ASliderMovesOutOfItsFace) {
    PlaceTwoParts();
    json guide{{"type", "Constraint"}, {"name", "Guide"}, {"kind", "Slider"}, {"asBuilt", true}, {"body", "Two"}, {"toolBody", "One"}};
    // The face has this ID in the part, and another one in the assembly.
    guide["toolFace"] = "body_1/face/0";
    EXPECT_TRUE(Says(Fails("add_feature", guide), "list_faces"));
    guide["toolFace"] = "left";
    Do("add_feature", guide);
    const auto moved = Do("change_feature", {{"feature", "Guide"}, {"offset", 15}});
    EXPECT_EQ(moved["feature"], session.ListFeatures().back().id) << "not the first part, which is built again too";
    EXPECT_NEAR(Do("list_bodies")[1]["box"]["min"][0].get<double>(), -15.0, 1.0e-4);
}

TEST_F(ModelRequestsTest, CollisionsAreFoundWhereThePartsAre) {
    PlaceTwoParts();
    const auto found = Do("check_collisions");
    ASSERT_EQ(found["overlaps"].size(), 1U);
    EXPECT_EQ(found["overlaps"][0]["names"], json({"One", "Two"}));
    EXPECT_NEAR(found["overlaps"][0]["volume"].get<double>(), 8000.0, 0.1);
    EXPECT_TRUE(Says(Fails("check_collisions", {{"bodies", {"One"}}}), "two bodies"));

    session.Undo();
    AddBox("Near", 23.0);
    EXPECT_TRUE(Do("check_collisions")["overlaps"].empty());
    EXPECT_FALSE(Do("check_collisions", {{"gap", 2}}).contains("tooClose"));
    EXPECT_NEAR(Do("check_collisions", {{"gap", 5}})["tooClose"][0]["distance"].get<double>(), 3.0, 1.0e-3);
}

TEST_F(ModelRequestsTest, CollisionsAreFoundWhileAJointMoves) {
    PlaceTwoParts();
    Do("add_feature", {{"type", "Constraint"}, {"name", "Guide"}, {"kind", "Slider"}, {"asBuilt", true}, {"body", "Two"}, {"toolBody", "One"}, {"toolFace", "left"}});
    EXPECT_TRUE(Says(Fails("check_collisions", {{"joint", "Guide"}}), "from and to"));
    EXPECT_TRUE(Says(Fails("check_collisions", {{"joint", "One"}, {"from", 0}, {"to", 1}}), "no angle or offset"));
    const auto before = session.ContentId();
    const auto found = Do("check_collisions", {{"joint", "Guide"}, {"from", -40}, {"to", 40}, {"steps", 16}});
    EXPECT_EQ(session.ContentId(), before);
    EXPECT_EQ(found["positions"], 17);
    ASSERT_EQ(found["overlaps"].size(), 1U);
    const auto& clash = found["overlaps"][0];
    EXPECT_NEAR(clash["largestVolume"].get<double>(), 8000.0, 0.1);
    EXPECT_NEAR(clash["largestAt"].get<double>(), 0.0, 1.0e-6);
    EXPECT_EQ(clash["ranges"], json({{-15.0, 15.0}})) << "at 20 they only touch";

    // A turned part moves from where it is, not from the origin: its corners leave the cube below it.
    Do("remove_feature", {{"feature", "Guide"}});
    Do("add_feature", {{"type", "Constraint"}, {"name", "Hinge"}, {"kind", "Rotational"}, {"asBuilt", true}, {"body", "Two"}, {"toolBody", "One"}, {"toolFace", "top"}});
    Do("change_feature", {{"feature", "Hinge"}, {"angleDeg", 30}});
    const auto turned = Do("check_collisions", {{"joint", "Hinge"}, {"from", 45}, {"to", 90}, {"steps", 1}});
    EXPECT_NEAR(turned["overlaps"][0]["largestVolume"].get<double>(), 8000.0, 0.5);
    EXPECT_NEAR(turned["overlaps"][0]["largestAt"].get<double>(), 90.0, 1.0e-6);
}

TEST_F(ModelRequestsTest, UndoSaysWhatIsThere) {
    AddBox("One");
    AddBox("Two", 100.0);
    auto now = Do("undo");
    EXPECT_EQ(now["bodies"].size(), 1U);
    EXPECT_EQ(now["features"], 1);
    EXPECT_EQ(now["lastFeature"], "One");
    now = Do("redo");
    EXPECT_EQ(now["bodies"].size(), 2U);
    Do("undo");
    now = Do("undo");
    EXPECT_TRUE(now["bodies"].empty());
    EXPECT_FALSE(now.contains("lastFeature"));
}

TEST_F(ModelRequestsTest, PlacesInASketchFollowTheirFormulas) {
    session.SetSketchSolver(spark3d::sketch::SolveConstraints);
    Do("set_parameters", {{"values", {{"w", 20}, {"h", 10}}}});
    const auto boxOf = [&](const json& shapes, const char* plane) {
        const auto sketch = Do("add_feature", {{"type", "Sketch"}, {"plane", plane}, {"shapes", shapes}});
        const auto body = Do("add_feature", {{"type", "ExtrudeSketch"}, {"sketch", sketch["feature"]}, {"distance", 2}});
        return body["body"].get<std::string>();
    };
    const auto corner = boxOf({{{"kind", "rectangle"}, {"corner", {"w", "-h"}}, {"width", 5}, {"height", "h"}}}, "XY");
    const auto circle = boxOf({{{"kind", "circle"}, {"center", {"w / 2", 0}}, {"diameter", 4}}}, "XY");
    const auto lines = boxOf({{{"kind", "polyline"}, {"points", {{0, 0}, {"w", 0}, {"w", "h"}, {0, "h"}}}, {"closed", true}}}, "XY");
    const auto space = boxOf({{{"kind", "rectangle"}, {"center", {"w", 0, "h"}}, {"width", 4}, {"height", 6}}}, "XZ");
    Do("set_parameters", {{"values", {{"w", 30}, {"h", 14}}}});
    std::map<std::string, json> boxes;
    for (const auto& body : Do("list_bodies")) {
        boxes[body["id"]] = body["box"];
    }
    const auto isAt = [&](const std::string& body, int axis, double low, double high) {
        EXPECT_NEAR(boxes[body]["min"][static_cast<std::size_t>(axis)].get<double>(), low, 1.0e-3) << body << " " << axis;
        EXPECT_NEAR(boxes[body]["max"][static_cast<std::size_t>(axis)].get<double>(), high, 1.0e-3) << body << " " << axis;
    };
    isAt(corner, 0, 30.0, 35.0);
    isAt(corner, 1, -14.0, 0.0);
    isAt(circle, 0, 13.0, 17.0);
    isAt(circle, 1, -2.0, 2.0);
    isAt(lines, 0, 0.0, 30.0);
    isAt(lines, 1, 0.0, 14.0);
    isAt(space, 0, 28.0, 32.0);
    isAt(space, 2, 11.0, 17.0);
}

TEST_F(ModelRequestsTest, APlaceThatCannotFollowItsFormulaIsRefused) {
    session.SetSketchSolver(spark3d::sketch::SolveConstraints);
    Do("set_parameters", {{"values", {{"w", 0}}}});
    EXPECT_TRUE(Says(Fails("add_feature", {{"type", "Sketch"}, {"plane", "XY"}, {"shapes", {{{"kind", "circle"}, {"center", {"w", 5}}, {"diameter", 4}}}}}), "other than 0"));
    Do("add_feature", {{"type", "Sketch"}, {"plane", "XY"}, {"shapes", {{{"kind", "circle"}, {"center", {"0 * 2", "2 + 3"}}, {"diameter", 4}}}}});
}

TEST_F(ModelRequestsTest, SizesMustBeSaid) {
    EXPECT_TRUE(Says(Fails("add_feature", {{"type", "Box"}, {"dx", 10}, {"dy", 10}}), "needs dz"));
    EXPECT_TRUE(Says(Fails("add_feature", {{"type", "Cylinder"}}), "needs radius, height"));
    EXPECT_TRUE(session.ListFeatures().empty());
    AddBox("Block");
    EXPECT_TRUE(Says(Fails("add_feature", {{"type", "Hole"}, {"face", "top"}}), "diameter, depth"));
    EXPECT_TRUE(Says(Fails("add_feature", {{"type", "Hole"}, {"face", "top"}, {"diameter", 3}}), "throughAll"));
    const auto hole = Do("add_feature", {{"type", "Hole"}, {"face", "top"}, {"diameter", 3}, {"throughAll", true}});
    EXPECT_TRUE(Says(hole["notes"][0], "center of the face"));
    const auto placed = Do("add_feature", {{"type", "Hole"}, {"face", "top"}, {"diameter", 3}, {"depth", 4}, {"at", {5, 5, 10}}});
    EXPECT_FALSE(placed.contains("notes"));
}

TEST_F(ModelRequestsTest, AScriptNamesTheSizesThatADocumentLeavesOut) {
    for (const auto type : {FeatureType::Box, FeatureType::Cylinder, FeatureType::Sphere, FeatureType::Cone, FeatureType::Torus}) {
        FeatureNode bare;
        bare.type = type;
        ASSERT_TRUE(session.AddFeature(bare).ok);
    }
    const auto script = api.WriteScript();
    ASSERT_TRUE(script.ok) << script.error;
    const auto values = [&](const char* body) { return session.GetBodyVolume(body).value; };
    const double pi = std::numbers::pi;
    EXPECT_TRUE(Says(script.value, "dz: 10")) << script.value;
    EXPECT_NEAR(values("body_1"), 1000.0, 1.0e-6);
    EXPECT_NEAR(values("body_2"), pi * 250.0, 1.0e-3);
    EXPECT_NEAR(values("body_3"), pi * 125.0 * 4.0 / 3.0, 1.0e-3);
    EXPECT_NEAR(values("body_4"), pi * 10.0 / 3.0 * (25.0 + 10.0 + 4.0), 1.0e-3) << "radii 5 and 2";
    EXPECT_NEAR(values("body_5"), 2.0 * pi * pi * 10.0 * 4.0, 1.0e-2) << "radii 10 and 2";
    for (const char* text : {"radiusBottom: 5", "radiusTop: 2", "majorRadius: 10", "minorRadius: 2"}) {
        EXPECT_TRUE(Says(script.value, text)) << text;
    }
}

TEST_F(ModelRequestsTest, UnknownFieldsOfAShapeAreRefused) {
    const auto shape = [](json fields) { return json{{"type", "Sketch"}, {"plane", "XY"}, {"shapes", json::array({std::move(fields)})}}; };
    const auto error = Fails("add_feature", shape({{"kind", "circle"}, {"center", {0, 0}}, {"diameter", 5}, {"angle", 3}}));
    EXPECT_TRUE(Says(error, "no field 'angle'") && Says(error, "radius")) << error;
    Do("add_feature", shape({{"kind", "circle"}, {"center", {0, 0}}, {"diameter", 5}, {"construction", true}}));
}

TEST_F(ModelRequestsTest, AnArcCanRunClockwise) {
    for (const bool clockwise : {false, true}) {
        const json arc = {{"kind", "arc"}, {"center", {0, 0}}, {"from", {10, 0}}, {"to", {0, 10}}, {"clockwise", clockwise}};
        const json chord = {{"kind", "line"}, {"from", {0, 10}}, {"to", {10, 0}}};
        const auto sketch = Do("add_feature", {{"type", "Sketch"}, {"plane", "XY"}, {"shapes", {arc, chord}}});
        const auto body = Do("add_feature", {{"type", "ExtrudeSketch"}, {"sketch", sketch["feature"]}, {"distance", 1}})["body"].get<std::string>();
        const double quarter = 25.0 * std::numbers::pi;
        EXPECT_NEAR(session.GetBodyVolume(body).value, clockwise ? 3.0 * quarter + 50.0 : quarter - 50.0, 1.0e-3);
    }
}

TEST_F(ModelRequestsTest, TwoFeaturesNeverShareAName) {
    AddBox("Block");
    const auto second = Do("add_feature", {{"type", "Box"}, {"name", "Block"}, {"dx", 5}, {"dy", 5}, {"dz", 5}});
    EXPECT_EQ(second["name"], "Block (2)");
    EXPECT_TRUE(Says(second["notes"][0], "'Block (2)'"));
    Do("change_feature", {{"feature", "Block"}, {"name", "Block"}, {"dz", 12}});
    EXPECT_EQ(session.ListFeatures().front().name, "Block");
}

TEST_F(ModelRequestsTest, AnErrorNamesTheWayOut) {
    AddBox("Block");
    const auto sketch = Do("add_feature", {{"type", "Sketch"}, {"face", "top"}, {"shapes", {{{"kind", "circle"}, {"center", {20, 10, 10}}, {"diameter", 5}}}}})["feature"];
    const json cut = {{"type", "ExtrudeSketch"}, {"sketch", sketch}, {"body", "Block"}, {"operation", "Cut"}};
    json outwards = cut;
    outwards["distance"] = 4;
    EXPECT_TRUE(Says(Fails("add_feature", outwards), "AgainstNormal"));
    json through = cut;
    through["extent"] = "ThroughAll";
    through["side"] = "BothSides";
    EXPECT_TRUE(Says(Fails("add_feature", through), "in place of BothSides"));
    through["side"] = "AgainstNormal";
    Do("add_feature", through);
}

TEST_F(ModelRequestsTest, FindsTheEdgesOfAFaceAndTheFacesAtAnEdge) {
    AddBox("Block");
    Do("add_feature", {{"type", "Hole"}, {"face", "top"}, {"diameter", 6}, {"throughAll", true}});
    const auto edges = Do("list_edges", {{"face", "top"}});
    ASSERT_EQ(edges.size(), 5U) << "four straight ones and the hole";
    for (const auto& edge : edges) {
        EXPECT_NEAR(edge["middle"][2].get<double>(), 10.0, 1.0e-6);
        EXPECT_EQ(Do("list_faces", {{"edge", edge["id"]}}).size(), 2U);
    }
    std::string round;
    for (const auto& face : Do("list_faces")) {
        round = face["kind"] == "cylinder" ? face["id"].get<std::string>() : round;
    }
    EXPECT_EQ(Do("list_edges", {{"face", round}}).size(), 2U) << "without the line on which it closes";
    AddBox("Other", 100.0);
    EXPECT_EQ(Do("list_edges", {{"face", round}}).size(), 2U) << "the face says which body it is on";
    EXPECT_TRUE(Says(Fails("list_edges", {{"body", "Block"}, {"face", "body_1/face/99"}}), "There is no face"));
}

TEST_F(ModelRequestsTest, TheMiddleOfARoundEdgeLiesOnIt) {
    Do("add_feature", {{"type", "Cylinder"}, {"radius", 5}, {"height", 10}});
    for (const auto& edge : Do("list_edges")) {
        EXPECT_NEAR(std::hypot(edge["middle"][0].get<double>(), edge["middle"][1].get<double>()), 5.0, 1.0e-6);
    }
}

TEST_F(ModelRequestsTest, DescribesTheKindsThatAreAskedFor) {
    const auto all = Do("list_feature_types");
    EXPECT_FALSE(all[0].contains("parameters"));
    EXPECT_LT(all.dump().size(), 25000U);
    const auto some = Do("list_feature_types", {{"types", {"Hole", "RevolveSketch"}}});
    ASSERT_EQ(some.size(), 2U);
    EXPECT_TRUE(Says(some[0]["parameters"]["diameter"], "needed"));
    EXPECT_TRUE(Says(some[1]["parameters"]["angleDeg"], "360 when left out"));
    EXPECT_TRUE(Says(Fails("list_feature_types", {{"types", {"Hoel"}}}), "Choose one of these"));
}

TEST_F(ModelRequestsTest, TheTextIsRightAboutAnglesAndPlanes) {
    EXPECT_NEAR(Do("evaluate", {{"formula", "sin(deg2rad(30))"}}).get<double>(), 0.5, 1.0e-12);
    const auto axis = [&](const char* plane) {
        return Do("add_feature", {{"type", "Sketch"}, {"plane", plane}, {"shapes", {{{"kind", "circle"}, {"center", {0, 0}}, {"radius", 5}}}}})["frame"]["xDirection"];
    };
    EXPECT_EQ(axis("XY"), json({1.0, 0.0, 0.0}));
    EXPECT_EQ(axis("XZ"), json({-1.0, 0.0, 0.0}));
    EXPECT_EQ(axis("YZ"), json({0.0, 1.0, 0.0}));
}

} // namespace
