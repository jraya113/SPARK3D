// Cabinets, storage bins, bricks, fan parts and steel connections: valid solids, the right number of parts, no two parts
// in one place, and the same result each time.
#include "spark3d/document/browser_notes.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/trade/builders.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

using namespace spark3d;
using document::DocumentSession;
using kernel::KernelAdapter;
using nlohmann::json;

namespace {

const json kCabinet{{"width", 600.0}, {"height", 720.0}, {"depth", 560.0}, {"board", 18.0}, {"back", 6.0}, {"shelves", 1}, {"tabs", false}, {"material", "Birch Plywood"}};
const json kKitchen{{"units", "600d, 600, 800s, 600"}, {"height", 720.0}, {"depth", 560.0}, {"plinth", 150.0}, {"board", 18.0}, {"wall_units", true}, {"hob", true}};
const json kBin{{"width", 2}, {"depth", 1}, {"height", 3}, {"columns", 2}, {"rows", 1}, {"lip", true}, {"label", true}, {"scoop", true}, {"magnets", true}};
const json kBaseplate{{"width", 100.0}, {"depth", 90.0}, {"magnets", false}};
const json kBrick{{"width", 2}, {"length", 4}, {"type", "Brick"}, {"color", "red"}, {"fit", 0.0}};
const json kWall{{"shape", "Wall"}, {"width", 12}, {"depth", 2}, {"layers", 3}, {"list", ""}, {"color", "red"}, {"fit", 0.0}};
const json kGuard{{"size", "120 mm"}, {"thickness", 3.0}, {"gap", 8.0}, {"bar", 2.0}};
const json kWheel{{"type", "Propeller"}, {"diameter", 120.0}, {"hub", 20.0}, {"height", 12.0}, {"pitch", 80.0}, {"bore", 5.0}, {"blades", 3}};

json With(json answers, const json& changes) {
    answers.update(changes);
    return answers;
}

trade::Design Planned(const char* builder, const json& answers, const document::ICommandSession& session = DocumentSession()) {
    auto design = trade::Plan(builder, answers.dump(), session);
    EXPECT_TRUE(design) << builder << ": " << design.error;
    return design ? design.value : trade::Design{};
}

std::string WhyNot(const char* builder, const json& answers, const document::ICommandSession& session = DocumentSession()) {
    const auto design = trade::Plan(builder, answers.dump(), session);
    return design ? std::string() : design.error;
}

double VolumeOf(const kernel::Shape& shape) {
    return KernelAdapter::ComputeVolume(shape).value;
}

void ExpectValid(const DocumentSession& session) {
    for (const auto& body : session.ListBodies()) {
        const auto shape = session.GetBodyShape(body.id);
        ASSERT_TRUE(shape) << body.id;
        const auto report = session.ValidateBody(body.id); // By BRepCheck_Analyzer
        EXPECT_TRUE(report.isValid) << body.id;
        EXPECT_EQ(report.solidCount, 1) << body.id;
        EXPECT_GT(VolumeOf(shape.value), 1.0) << body.id;
    }
}

/// Makes the design in an empty part and checks its solids.
std::vector<document::BodySummary> Built(const trade::Design& design) {
    DocumentSession session;
    const auto built = trade::BuildInPart(design, session);
    EXPECT_TRUE(built) << design.name << ": " << built.error;
    ExpectValid(session);
    return session.ListBodies();
}

/// How much two of the bodies share, at most
double LargestOverlap(const DocumentSession& session) {
    const auto bodies = session.ListBodies();
    const auto apart = [](const kernel::BoundingBox& a, const kernel::BoundingBox& b) {
        constexpr double kTouch = 1.0e-3;
        return a.max.x < b.min.x + kTouch || b.max.x < a.min.x + kTouch || a.max.y < b.min.y + kTouch || b.max.y < a.min.y + kTouch ||
               a.max.z < b.min.z + kTouch || b.max.z < a.min.z + kTouch;
    };
    double most = 0.0;
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        for (std::size_t j = i + 1; j < bodies.size(); ++j) {
            if (apart(bodies[i].bounds, bodies[j].bounds)) {
                continue;
            }
            const auto shared = KernelAdapter::Boolean(session.GetBodyShape(bodies[i].id).value, session.GetBodyShape(bodies[j].id).value, kernel::BooleanOp::Common);
            if (shared && VolumeOf(shared.value) > most) {
                most = VolumeOf(shared.value);
            }
        }
    }
    return most;
}

/// A document with one box, and the ID of its face that looks this way
struct Boxed {
    DocumentSession session;
    std::string body;
    Boxed(double x, double y, double z) {
        document::FeatureNode box;
        box.type = document::FeatureType::Box;
        box.name = "Box";
        box.parameters = {{document::param::kDx, x}, {document::param::kDy, y}, {document::param::kDz, z}};
        EXPECT_TRUE(session.AddFeature(box).ok);
        body = session.ListBodies().front().id;
    }
    [[nodiscard]] json Face(const kernel::Vec3& way) const {
        for (const auto& face : session.ListFaces(body)) {
            if (face.info.normal.x * way.x + face.info.normal.y * way.y + face.info.normal.z * way.z > 0.99) {
                return {{"face", face.id}};
            }
        }
        return {};
    }
};

} // namespace

TEST(TradeTest, EveryBuilderHasAnId) {
    const auto ids = trade::BuilderIds();
    EXPECT_EQ(std::set<std::string>(ids.begin(), ids.end()).size(), ids.size());
    for (const auto& id : ids) {
        EXPECT_TRUE(trade::HasBuilder(id));
    }
    EXPECT_FALSE(trade::HasBuilder("cabinet.boat"));
    EXPECT_NE(WhyNot("cabinet.boat", json::object()), "");
    EXPECT_NE(WhyNot("cabinet.box", json::object()), ""); // No answers
}

TEST(TradeTest, ACabinetHasItsPanelsAndOutsideSizes) {
    const auto design = Planned("cabinet.box", kCabinet);
    EXPECT_EQ(design.placed.size(), 6u); // Two sides, bottom, top, back, shelf
    EXPECT_EQ(design.parts.size(), 4u);  // The sides are equal, and so are bottom and top.
    DocumentSession session;
    ASSERT_TRUE(trade::BuildInPart(design, session));
    ExpectValid(session);
    EXPECT_LT(LargestOverlap(session), 1.0e-3);
    kernel::Vec3 high{};
    for (const auto& body : session.ListBodies()) {
        high = {std::max(high.x, body.bounds.max.x), std::max(high.y, body.bounds.max.y), std::max(high.z, body.bounds.max.z)};
    }
    EXPECT_NEAR(high.x, 600.0, 0.01);
    EXPECT_NEAR(high.y, 560.0, 0.01);
    EXPECT_NEAR(high.z, 720.0, 0.01);
}

TEST(TradeTest, TabsFitIntoTheirSlots) {
    const auto design = Planned("cabinet.box", With(kCabinet, {{"tabs", true}, {"shelves", 0}}));
    DocumentSession session;
    ASSERT_TRUE(trade::BuildInPart(design, session));
    ExpectValid(session);
    EXPECT_LT(LargestOverlap(session), 1.0e-3);
    // A tab reaches the outside of the side.
    const auto bodies = session.ListBodies();
    EXPECT_TRUE(std::any_of(bodies.begin(), bodies.end(), [](const auto& b) { return b.bounds.max.x - b.bounds.min.x > 599.9; }));
}

TEST(TradeTest, MoreShelvesOnlyAddShelves) {
    const auto one = Planned("cabinet.box", kCabinet);
    const auto three = Planned("cabinet.box", With(kCabinet, {{"shelves", 3}}));
    EXPECT_EQ(three.placed.size(), one.placed.size() + 2);
    EXPECT_EQ(three.parts.size(), one.parts.size());
    EXPECT_NE(WhyNot("cabinet.box", With(kCabinet, {{"shelves", 40}})), "");
    EXPECT_NE(WhyNot("cabinet.box", With(kCabinet, {{"width", 40.0}})), "");
}

TEST(TradeTest, AKitchenHasAllPanelsAndNoneInAnother) {
    const auto design = Planned("cabinet.kitchen", kKitchen);
    // Base units: 5 + 3 drawers with handles, 6 + door and handle, 6 with rails + 2 doors and handles, 6 + door and handle.
    const std::size_t base = (5 + 6) + (6 + 2) + (6 + 4) + (6 + 2);
    // Wall units: a hood, 6 + 2, 6 + 4, 6 + 2. And plinth, worktop, sink, tap, hob.
    const std::size_t wall = 1 + 8 + 10 + 8;
    EXPECT_EQ(design.placed.size(), base + wall + 5);
    EXPECT_LT(design.parts.size(), design.placed.size() / 2);
    DocumentSession session;
    const auto built = trade::BuildInPart(design, session);
    ASSERT_TRUE(built) << built.error;
    EXPECT_EQ(session.ListBodies().size(), design.placed.size());
    ExpectValid(session);
    EXPECT_LT(LargestOverlap(session), 1.0e-3);
}

TEST(TradeTest, UnitsThatMakeNoSenseAreRefused) {
    EXPECT_NE(WhyNot("cabinet.kitchen", With(kKitchen, {{"units", ""}})), "");
    EXPECT_NE(WhyNot("cabinet.kitchen", With(kKitchen, {{"units", "600, wide"}})), "");
    EXPECT_NE(WhyNot("cabinet.kitchen", With(kKitchen, {{"units", "20"}})), "");
    EXPECT_NE(WhyNot("cabinet.kitchen", With(kKitchen, {{"units", "300d"}})), ""); // Too narrow for the hob
    EXPECT_EQ(WhyNot("cabinet.kitchen", With(kKitchen, {{"units", "300d"}, {"hob", false}})), "");
}

TEST(TradeTest, ABinFollowsTheGrid) {
    const auto bodies = Built(Planned("gridfinity.bin", kBin));
    ASSERT_EQ(bodies.size(), 1u);
    const auto& b = bodies.front().bounds;
    EXPECT_NEAR(b.max.x - b.min.x, 83.5, 0.05);
    EXPECT_NEAR(b.max.y - b.min.y, 41.5, 0.05);
    EXPECT_NEAR(b.min.z, 0.0, 0.01);
    EXPECT_NEAR(b.max.z, 21.0 + 3.8, 0.05);
}

TEST(TradeTest, NothingStandsOutAtTheRoundCornersOfABin) {
    DocumentSession session;
    ASSERT_TRUE(trade::BuildInPart(Planned("gridfinity.bin", With(kBin, {{"height", 6}, {"columns", 1}})), session));
    const auto bin = session.ListBodies().front();
    const auto shape = session.GetBodyShape(bin.id).value;
    for (const double x : {bin.bounds.min.x, bin.bounds.max.x - 0.8}) {
        for (const double y : {bin.bounds.min.y, bin.bounds.max.y - 1.4}) {
            const auto corner = KernelAdapter::MakeBox(0.8, 1.4, 40.0, {x, y, 0.0}); // The round corner leaves this out.
            const auto shared = KernelAdapter::Boolean(shape, corner.value, kernel::BooleanOp::Common);
            EXPECT_LT(shared ? VolumeOf(shared.value) : 0.0, 1.0e-3) << x << ", " << y;
        }
    }
}

TEST(TradeTest, BinsOfManyShapesAreSolid) {
    for (const auto& changes : {json{{"lip", false}, {"label", false}, {"scoop", false}, {"magnets", false}}, json{{"width", 1}, {"columns", 1}},
                                json{{"width", 3}, {"depth", 2}, {"height", 6}, {"columns", 3}, {"rows", 2}}, json{{"height", 2}}}) {
        EXPECT_EQ(Built(Planned("gridfinity.bin", With(kBin, changes))).size(), 1u) << changes;
    }
    EXPECT_NE(WhyNot("gridfinity.bin", With(kBin, {{"columns", 9}})), "");
}

TEST(TradeTest, ABinStandsInItsBaseplate) {
    DocumentSession session;
    ASSERT_TRUE(trade::BuildInPart(Planned("gridfinity.baseplate", With(kBaseplate, {{"width", 84.0}, {"depth", 42.0}})), session));
    const auto plate = session.ListBodies().front();
    EXPECT_NEAR(plate.bounds.max.z, 4.25, 0.01);
    auto bin = Planned("gridfinity.bin", With(kBin, {{"magnets", false}}));
    bin.isInPlace = true; // On the plate, not beside it
    const auto built = trade::BuildInPart(bin, session);
    ASSERT_TRUE(built) << built.error;
    ExpectValid(session);
    EXPECT_LT(LargestOverlap(session), 1.0e-2);
}

TEST(TradeTest, ABaseplateFillsTheDrawer) {
    for (const bool magnets : {false, true}) {
        const auto bodies = Built(Planned("gridfinity.baseplate", With(kBaseplate, {{"magnets", magnets}})));
        ASSERT_EQ(bodies.size(), 1u);
        EXPECT_NEAR(bodies.front().bounds.max.x - bodies.front().bounds.min.x, 100.0, 0.01);
        EXPECT_NEAR(bodies.front().bounds.max.y - bodies.front().bounds.min.y, 90.0, 0.01);
    }
    EXPECT_NE(WhyNot("gridfinity.baseplate", With(kBaseplate, {{"width", 30.0}})), "");
}

TEST(TradeTest, BricksOfAllKindsAreSolid) {
    for (const auto& changes : {json::object(), json{{"width", 1}, {"length", 1}}, json{{"width", 1}, {"length", 6}}, json{{"type", "Plate"}},
                                json{{"type", "Tile"}, {"length", 2}}, json{{"fit", 0.1}}, json{{"width", 6}, {"length", 2}}}) {
        EXPECT_EQ(Built(Planned("bricks.brick", With(kBrick, changes))).size(), 1u) << changes;
    }
    const auto bodies = Built(Planned("bricks.brick", kBrick));
    EXPECT_NEAR(bodies.front().bounds.max.z, 9.6 + 1.7, 0.01);
    EXPECT_NEAR(bodies.front().bounds.max.y - bodies.front().bounds.min.y, 31.8, 0.01);
}

TEST(TradeTest, TheJointsOfAWallAreStaggered) {
    const auto design = Planned("bricks.model", kWall);
    EXPECT_EQ(design.placed.size(), 3u + 4u + 3u); // 4 4 4, then 2 4 4 2, then 4 4 4
    EXPECT_EQ(design.parts.size(), 2u);
    for (std::size_t i = 1; i < design.placed.size(); ++i) {
        EXPECT_GE(design.placed[i].place.origin.z, design.placed[i - 1].place.origin.z); // From the ground up
    }
}

TEST(TradeTest, BricksOfAModelOnlyTouchAtTheStuds) {
    for (const char* shape : {"Wall", "Tower", "Steps"}) {
        DocumentSession session;
        const auto design = Planned("bricks.model", With(kWall, {{"shape", shape}, {"width", 8}, {"depth", 6}, {"layers", 2}}));
        const auto built = trade::BuildInPart(design, session);
        ASSERT_TRUE(built) << shape << ": " << built.error;
        ExpectValid(session);
        // The studs fit between tubes and walls without play, so rounding leaves next to nothing.
        EXPECT_LT(LargestOverlap(session), 0.05) << shape;
    }
}

TEST(TradeTest, AnOwnListIsReadAndChecked) {
    const auto own = [](const char* list) { return With(kWall, {{"shape", "Own list"}, {"list", list}}); };
    const auto design = Planned("bricks.model", own("4x2@0,0,0 blue; 2x4p@0,0,3; 2x4@20,0,9 green"));
    ASSERT_EQ(design.placed.size(), 3u);
    EXPECT_EQ(design.parts[0].name, "Brick 2 x 4 blue");
    EXPECT_EQ(design.parts[1].name, "Plate 2 x 4 red");
    EXPECT_NE(design.note.find("nothing below"), std::string::npos);
    EXPECT_NE(WhyNot("bricks.model", own("2x4@0,0,0; 2x4@1,0,2")).find("same place"), std::string::npos);
    EXPECT_NE(WhyNot("bricks.model", own("two bricks")), "");
    EXPECT_NE(WhyNot("bricks.model", own("2x4@0,0,0 pink")), "");
    EXPECT_NE(WhyNot("bricks.model", own("2x4@0,0,-1")), "");
    EXPECT_NE(WhyNot("bricks.model", own(" ")), "");
}

TEST(TradeTest, FanGuardsOfAllSizesAreSolid) {
    for (const char* size : {"40 mm", "92 mm", "120 mm", "200 mm"}) {
        EXPECT_EQ(Built(Planned("fans.guard", With(kGuard, {{"size", size}}))).size(), 1u) << size;
    }
    EXPECT_NE(WhyNot("fans.guard", With(kGuard, {{"size", "125 mm"}})), "");
}

TEST(TradeTest, WheelsHaveTheirBlades) {
    for (const auto& changes : {json::object(), json{{"type", "Axial"}, {"blades", 7}, {"hub", 45.0}, {"height", 25.0}, {"pitch", 120.0}},
                                json{{"type", "Impeller"}, {"blades", 9}, {"hub", 30.0}, {"height", 20.0}}}) {
        const auto bodies = Built(Planned("fans.wheel", With(kWheel, changes)));
        ASSERT_EQ(bodies.size(), 1u) << changes;
        EXPECT_NEAR(bodies.front().bounds.max.x, 120.0, 3.0) << changes; // The middle is at 60, and a blade points this way.
    }
    EXPECT_NE(WhyNot("fans.wheel", With(kWheel, {{"bore", 30.0}})), "");
}

TEST(TradeTest, AnOpeningIsCutIntoThePickedWall) {
    for (const bool grille : {false, true}) {
        Boxed wall(200.0, 3.0, 200.0);
        const json answers{{"face", wall.Face({0, -1, 0})}, {"size", "80 mm"}, {"depth", 3.0}, {"grille", grille}, {"gap", 8.0}, {"bar", 2.0}, {"right", 20.0}, {"up", -10.0}};
        const auto design = Planned("fans.opening", answers, wall.session);
        const auto built = trade::BuildInPart(design, wall.session);
        ASSERT_TRUE(built) << built.error;
        ExpectValid(wall.session);
        ASSERT_EQ(wall.session.ListBodies().size(), 1u);
        const double cut = 200.0 * 200.0 * 3.0 - VolumeOf(wall.session.GetBodyShape(wall.body).value);
        const double whole = 3.0 * (0.25 * 3.14159265 * (77.0 * 77.0 + 4 * 4.5 * 4.5));
        if (grille) {
            EXPECT_LT(cut, 0.9 * whole);
        } else {
            EXPECT_NEAR(cut, whole, 1.0);
        }
        EXPECT_NE(WhyNot("fans.opening", With(answers, {{"right", 90.0}}), wall.session), "");
    }
}

TEST(TradeTest, ABasePlateSitsOnTheEndOfAColumn) {
    Boxed column(100.0, 100.0, 1000.0);
    const json answers{{"face", column.Face({0, 0, -1})}, {"bolt", "M16"}, {"margin", 80.0}, {"thickness", 20.0}, {"bolts_per_side", 2}, {"ribs", true}};
    const auto built = trade::BuildInPart(Planned("steel.base_plate", answers, column.session), column.session);
    ASSERT_TRUE(built) << built.error;
    ExpectValid(column.session);
    const auto bodies = column.session.ListBodies();
    ASSERT_EQ(bodies.size(), 6u); // Column, plate, four ribs
    EXPECT_LT(LargestOverlap(column.session), 1.0e-3);
    EXPECT_NEAR(bodies[1].bounds.min.z, -20.0, 1.0e-3);
    EXPECT_NEAR(bodies[1].bounds.max.z, 0.0, 1.0e-3);
    EXPECT_NEAR(bodies[1].bounds.max.x - bodies[1].bounds.min.x, 260.0, 1.0e-3);
    EXPECT_GT(bodies[2].bounds.max.z, 50.0); // Up the column
    EXPECT_NE(WhyNot("steel.base_plate", With(answers, {{"margin", 10.0}}), column.session), "");
}

TEST(TradeTest, EndPlatesAreBoltedTogether) {
    Boxed beam(150.0, 1000.0, 300.0);
    const json answers{{"face", beam.Face({0, 1, 0})}, {"bolt", "M16"}, {"margin", 70.0}, {"thickness", 15.0}, {"bolts_per_side", 2}};
    const auto built = trade::BuildInPart(Planned("steel.end_plates", answers, beam.session), beam.session);
    ASSERT_TRUE(built) << built.error;
    ExpectValid(beam.session);
    // Beam, two plates, and four times a bolt, two washers and a nut
    EXPECT_EQ(beam.session.ListBodies().size(), 3u + 4u * 4u);
    EXPECT_LT(LargestOverlap(beam.session), 5.0);
}

TEST(TradeTest, AFinPlateStandsOnTheFace) {
    Boxed column(200.0, 200.0, 1000.0);
    const json answers{{"face", column.Face({1, 0, 0})}, {"bolt", "M20"}, {"length", 100.0}, {"thickness", 10.0}, {"bolts", 3}, {"shift", 100.0}};
    const auto built = trade::BuildInPart(Planned("steel.fin_plate", answers, column.session), column.session);
    ASSERT_TRUE(built) << built.error;
    ExpectValid(column.session);
    const auto bodies = column.session.ListBodies();
    ASSERT_EQ(bodies.size(), 2u);
    EXPECT_NEAR(bodies[1].bounds.min.x, 200.0, 1.0e-3);
    EXPECT_NEAR(bodies[1].bounds.max.x, 300.0, 1.0e-3);
    EXPECT_GT(bodies[1].bounds.max.z - bodies[1].bounds.min.z, 150.0); // It stands up.
}

TEST(TradeTest, OneUndoTakesBackWhatACommandMade) {
    Boxed box(10.0, 10.0, 10.0);
    auto copy = box.session.Copy();
    ASSERT_TRUE(trade::BuildInPart(Planned("cabinet.box", kCabinet), *copy));
    EXPECT_EQ(copy->ListBodies().size(), 7u);
    EXPECT_GT(copy->ListBodies()[1].bounds.min.x, 10.0); // Beside the box
    ASSERT_TRUE(box.session.Adopt("Cabinet", *copy).ok);
    EXPECT_EQ(box.session.ListBodies().size(), 7u);
    ASSERT_TRUE(box.session.Undo().ok);
    EXPECT_EQ(box.session.ListBodies().size(), 1u);
}

TEST(TradeTest, PartsOfAnAssemblyAreDocumentsOfTheirOwn) {
    const auto design = Planned("cabinet.box", kCabinet);
    document::ComponentLibrary library;
    std::vector<std::string> files;
    for (const auto& part : design.parts) {
        auto state = trade::BuildAlone(part);
        ASSERT_TRUE(state) << state.error;
        EXPECT_EQ(state.value.properties["material"], "Birch Plywood");
        files.push_back(part.name + ".SPARK");
        library.Drafts().Put(files.back(), std::move(state.value));
    }
    DocumentSession session;
    for (const char* number : {"1", "2"}) { // The second one stands beside the first.
        const auto placed = trade::PlaceParts(design, files, library, session);
        ASSERT_TRUE(placed.ok) << placed.error;
        EXPECT_EQ(session.ListFeatures().back().name, design.placed.back().name + ":" + number);
    }
    EXPECT_EQ(session.ListBodies().size(), 12u);
    EXPECT_EQ(document::ReadBrowserNotes(session).bodyColors.size(), 12u);
    EXPECT_LT(LargestOverlap(session), 1.0e-2);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(session.ListBodies().size(), 6u);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_TRUE(session.ListBodies().empty());
}

TEST(TradeTest, TheSameAnswersGiveTheSameThing) {
    for (const auto& [builder, answers] : std::map<const char*, json>{{"gridfinity.bin", kBin}, {"fans.wheel", kWheel}}) {
        std::vector<double> volumes;
        for (int i = 0; i < 2; ++i) {
            DocumentSession session;
            ASSERT_TRUE(trade::BuildInPart(Planned(builder, answers), session));
            volumes.push_back(VolumeOf(session.GetBodyShape(session.ListBodies().front().id).value));
        }
        EXPECT_DOUBLE_EQ(volumes[0], volumes[1]);
    }
}
