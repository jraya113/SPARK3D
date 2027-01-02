// Stack-ups of angles, and of distances at an angle to the sizes.
#include "spark3d/document/document_session.hpp"
#include "spark3d/mbd/stack_up.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace spark3d;
using namespace spark3d::mbd;
using document::FeatureNode;
using document::FeatureType;
using Kind = Contributor::Kind;

double Degrees(double off, double length) {
    return std::atan(off / length) * 180.0 / 3.14159265358979323846;
}

Size Within(double upper, double lower, SizeKind kind = SizeKind::Distance) {
    Size size;
    size.kind = kind;
    size.tolerance = SizeTolerance::Deviation;
    size.upper = upper;
    size.lower = lower;
    return size;
}

drawing::Sign Tolerance(drawing::Characteristic what, const std::string& value, std::vector<std::string> datums, bool isRound = false) {
    drawing::GeometricTolerance out;
    out.characteristic = what;
    out.value = value;
    out.diameter = isRound;
    out.datums = std::move(datums);
    return out;
}

class StackUpAngles : public ::testing::Test {
protected:
    std::string Add(const FeatureNode& node) {
        const auto made = session.AddFeature(node);
        EXPECT_TRUE(made.ok) << made.error;
        return made.ok && !made.affectedBodyIds.empty() ? made.affectedBodyIds.front() : std::string();
    }
    std::string Box(const Vec3& origin, const Vec3& size) {
        FeatureNode box;
        box.type = FeatureType::Box;
        box.origin = origin;
        box.parameters = {{"dx", size.x}, {"dy", size.y}, {"dz", size.z}};
        return Add(box);
    }
    /// Through the middle of the upper face, moved by this much
    void Hole(const std::string& body, double u, double v, double diameter) {
        FeatureNode hole;
        hole.type = FeatureType::Hole;
        hole.targetBodyId = body;
        hole.targetFaceId = Face(body, {0, 0, 1}).item;
        hole.parameters = {{"diameter", diameter}, {"throughAll", 1.0}, {"offsetU", u}, {"offsetV", v}};
        Add(hole);
    }
    [[nodiscard]] std::vector<Reference> Faces(const std::string& body, Feature::Shape shape, const Vec3& normal = {}) const {
        const PartFeatures part(session);
        std::vector<Reference> out;
        for (const auto& face : part.Faces()) {
            const auto* feature = part.Find(face);
            const auto& d = feature->direction;
            if (face.body == body && feature->shape == shape && (shape != Feature::Shape::Plane || d.x * normal.x + d.y * normal.y + d.z * normal.z > 0.999)) {
                out.push_back(face);
            }
        }
        EXPECT_FALSE(out.empty());
        return out.empty() ? std::vector<Reference>(1) : out;
    }
    [[nodiscard]] Reference Face(const std::string& body, const Vec3& normal) const { return Faces(body, Feature::Shape::Plane, normal).front(); }
    [[nodiscard]] Reference Round(const std::string& body) const { return Faces(body, Feature::Shape::Cylinder).front(); }
    [[nodiscard]] Vec3 Middle(const Reference& hole) const {
        const PartFeatures part(session);
        return part.Find(hole)->point;
    }
    int Write(std::vector<Reference> on, decltype(Annotation::content) content) {
        Annotation item;
        item.id = set.nextId++;
        item.on = std::move(on);
        item.content = std::move(content);
        set.items.push_back(item);
        return item.id;
    }
    [[nodiscard]] StackResult Solve(const Reference& from, const Reference& to, bool isAngle = true) const {
        StackUp stack;
        stack.from = from;
        stack.to = to;
        stack.isAngle = isAngle;
        return Solve(stack);
    }
    [[nodiscard]] StackResult Solve(const StackUp& stack) const {
        const PartFeatures part(session);
        return StackModel(session, part, set).Solve(stack);
    }
    /// A plate of 80 x 50 x 12 with two holes that are 40 and 30 apart, so 50 in a straight line
    std::string PlateWithTwoHoles() {
        const auto body = Box({0, 0, 0}, {80, 50, 12});
        Hole(body, -15.0, -20.0, 8.0);
        Hole(body, 15.0, 20.0, 8.0);
        holes = Faces(body, Feature::Shape::Cylinder);
        EXPECT_EQ(holes.size(), 2U);
        if (holes.size() == 2 && Middle(holes[0]).x > Middle(holes[1]).x) {
            std::swap(holes[0], holes[1]);
        }
        return body;
    }

    document::DocumentSession session;
    AnnotationSet set;
    std::vector<Reference> holes; // Of PlateWithTwoHoles
};

TEST_F(StackUpAngles, SlantedDistanceByTheSizesInBothDirections) {
    const auto body = PlateWithTwoHoles();
    const auto left = Face(body, {-1, 0, 0});
    const auto front = Face(body, {0, -1, 0});
    auto result = Solve(holes[0], holes[1], false);
    ASSERT_EQ(result.chain.size(), 1U) << result.problem;
    EXPECT_EQ(result.chain[0].kind, Kind::Model);

    for (const auto& hole : holes) {
        Write({left, hole}, Within(0.1, -0.1));
        Write({front, hole}, Within(0.2, 0.0));
    }
    StackUp stack;
    stack.from = holes[0];
    stack.to = holes[1];
    result = Solve(stack);
    ASSERT_EQ(result.chain.size(), 4U) << result.problem;
    EXPECT_NEAR(result.nominal, 50.0, 1e-6);
    EXPECT_NEAR(result.highest - result.nominal, 0.8 * 0.2 + 0.6 * 0.2, 1e-6);
    EXPECT_NEAR(result.nominal - result.lowest, 0.8 * 0.2 + 0.6 * 0.2, 1e-6);
    EXPECT_NEAR(result.deviation, std::sqrt(2.0 * 0.08 * 0.08 + 2.0 * 0.06 * 0.06) / 3.0, 1e-9);
    ASSERT_EQ(result.notes.size(), 1U);
    EXPECT_NE(result.notes[0].find("at an angle"), std::string::npos);
    const auto slanted = std::count_if(result.chain.begin(), result.chain.end(), [](const auto& step) { return std::abs(step.factor - 0.8) < 1e-9; });
    EXPECT_EQ(slanted, 2);

    // A tolerance on trial is the one of the size, not its part along the distance.
    const auto sizeAcross = std::find_if(result.chain.begin(), result.chain.end(), [](const auto& step) { return step.factor > 0.7; });
    stack.tried[sizeAcross->key] = 0.0;
    EXPECT_NEAR(Solve(stack).highest - 50.0, 0.8 * 0.1 + 0.6 * 0.2, 1e-6);
    EXPECT_NE(ReportCsv(stack, result).find("(counts by 0.8)"), std::string::npos) << ReportCsv(stack, result);

    // A size from hole to hole is shorter.
    Write({holes[0], holes[1]}, Within(0.05, -0.05));
    result = Solve(holes[0], holes[1], false);
    ASSERT_EQ(result.chain.size(), 1U);
    EXPECT_NEAR(result.highest, 50.05, 1e-6);
}

TEST_F(StackUpAngles, SlantedDistanceByPositions) {
    const auto body = PlateWithTwoHoles();
    const auto left = Face(body, {-1, 0, 0});
    const auto front = Face(body, {0, -1, 0});
    Write({Face(body, {0, 0, -1})}, drawing::Sign{drawing::Datum{"A"}});
    Write({left}, drawing::Sign{drawing::Datum{"B"}});
    Write({front}, drawing::Sign{drawing::Datum{"C"}});
    const auto position = Tolerance(drawing::Characteristic::Position, "0.2", {"A", "B", "C"}, true);
    Write({holes[0]}, position);
    Write({holes[1]}, position);
    auto result = Solve(holes[0], holes[1], false);
    ASSERT_EQ(result.problem, "");
    EXPECT_NEAR(result.nominal, 50.0, 1e-6);
    EXPECT_NEAR(result.highest - result.nominal, 0.2, 1e-6) << "Half of the round zone for each hole, in any direction";
    EXPECT_TRUE(result.notes.empty());

    // One hole by its position, the other one by sizes: the round zone counts once, not for each direction.
    set.items.pop_back();
    Write({left, holes[1]}, Within(0.1, -0.1));
    Write({front, holes[1]}, Within(0.1, -0.1));
    result = Solve(holes[0], holes[1], false);
    ASSERT_EQ(result.problem, "");
    EXPECT_NEAR(result.nominal, 50.0, 1e-6);
    EXPECT_NEAR(result.highest - result.nominal, 0.1 + 0.8 * 0.1 + 0.6 * 0.1, 1e-6);
    EXPECT_EQ(std::count_if(result.chain.begin(), result.chain.end(), [](const auto& step) { return step.kind == Kind::Geometric; }), 1);
}

TEST_F(StackUpAngles, DatumsMayBeOffThemselves) {
    const auto body = PlateWithTwoHoles();
    const auto left = Face(body, {-1, 0, 0});
    Write({left}, drawing::Sign{drawing::Datum{"A"}});
    Write({holes[0]}, drawing::Sign{drawing::Datum{"B"}});
    Write({holes[0]}, Tolerance(drawing::Characteristic::Position, "0.2", {"A"}, true));
    auto result = Solve(left, holes[0], false);
    ASSERT_EQ(result.problem, "");
    EXPECT_NEAR(result.highest - result.nominal, 0.1, 1e-6);
    Write({holes[1]}, Tolerance(drawing::Characteristic::Position, "0.1", {"B"}, true));
    result = Solve(left, holes[1], false);
    ASSERT_EQ(result.problem, "");
    EXPECT_NEAR(result.highest - result.nominal, 0.15, 1e-6);
    EXPECT_NEAR(Solve(holes[0], holes[1], false).highest - 50.0, 0.05, 1e-6) << "Seen from B, its own place does not matter";
}

TEST_F(StackUpAngles, AnglesThatAreWritten) {
    const auto body = Box({0, 0, 0}, {80, 50, 12});
    FeatureNode chamfer;
    chamfer.type = FeatureType::Chamfer;
    chamfer.targetBodyId = body;
    for (const auto& edge : session.ListEdges(body)) {
        const PartFeatures part(session);
        const auto* found = part.Find({body, edge.id, true});
        if (found && std::abs(found->middle.x - 80.0) < 1e-6 && std::abs(found->middle.z - 12.0) < 1e-6) {
            chamfer.targetEdgeIds = {edge.id};
        }
    }
    chamfer.parameters = {{"distance", 4.0}};
    Add(chamfer);
    const double half = std::sqrt(0.5);
    const auto slant = Face(body, {half, 0, half});
    const auto top = Face(body, {0, 0, 1});
    const auto side = Face(body, {1, 0, 0});
    const auto bottom = Face(body, {0, 0, -1});
    Write({top, slant}, Within(1.0, 0.0, SizeKind::Angle));
    auto result = Solve(top, slant);
    ASSERT_EQ(result.chain.size(), 1U) << result.problem;
    EXPECT_NEAR(result.nominal, 45.0, 1e-6);
    EXPECT_NEAR(result.lowest, 45.0, 1e-6);
    EXPECT_NEAR(result.highest, 46.0, 1e-6);
    EXPECT_NEAR(Solve(slant, top).highest, 46.0, 1e-6);

    // What the slant gains from the top, it loses from the side.
    Write({top, side}, Within(0.25, -0.25, SizeKind::Angle));
    result = Solve(slant, side);
    ASSERT_EQ(result.chain.size(), 2U) << result.problem;
    EXPECT_NEAR(result.nominal, 45.0, 1e-6);
    EXPECT_NEAR(result.lowest, 43.75, 1e-6);
    EXPECT_NEAR(result.highest, 45.25, 1e-6);
    EXPECT_TRUE(result.notes.empty());

    // The distance of the other side holds all over the face, which is 76 long there.
    Write({bottom, top}, Within(0.1, -0.1));
    result = Solve(bottom, slant);
    ASSERT_EQ(result.chain.size(), 2U) << result.problem;
    EXPECT_NEAR(result.highest, 46.0 + Degrees(0.2, 76.0), 1e-6);

    StackUp stack;
    stack.from = top;
    stack.to = slant;
    stack.isAngle = true;
    EXPECT_NE(ReportCsv(stack, Solve(stack), document::LengthUnit::Inch).find("Unit,degrees"), std::string::npos);
    EXPECT_NE(ReportCsv(stack, Solve(stack), document::LengthUnit::Inch).find("Worst case,45,46"), std::string::npos);
}

TEST_F(StackUpAngles, TolerancesOfDirectionOverTheLengthOfAHole) {
    const auto body = PlateWithTwoHoles();
    const auto bottom = Face(body, {0, 0, -1});
    auto result = Solve(bottom, holes[0]);
    ASSERT_EQ(result.chain.size(), 1U) << result.problem;
    EXPECT_EQ(result.chain[0].kind, Kind::Model);
    EXPECT_TRUE(result.chain[0].open);
    set.general = GeneralTolerance::Medium;
    EXPECT_NEAR(Solve(bottom, holes[0]).highest, 90.5, 1e-6) << "ISO 2768-m has 0.5 degrees from 10 to 50 mm";

    Write({bottom}, drawing::Sign{drawing::Datum{"A"}});
    Write({holes[0]}, Tolerance(drawing::Characteristic::Perpendicularity, "0.1", {"A"}, true));
    result = Solve(bottom, holes[0]);
    ASSERT_EQ(result.problem, "");
    EXPECT_NEAR(result.nominal, 90.0, 1e-6);
    EXPECT_NEAR(result.highest, 90.0 + Degrees(0.1, 12.0), 1e-6);
    EXPECT_NEAR(result.lowest, 90.0 - Degrees(0.1, 12.0), 1e-6);
    EXPECT_TRUE(result.notes.empty());

    // The closer one of two tolerances decides.
    Write({holes[0]}, Tolerance(drawing::Characteristic::Position, "0.5", {"A"}, true));
    EXPECT_NEAR(Solve(bottom, holes[0]).highest, 90.0 + Degrees(0.1, 12.0), 1e-6);
}

TEST_F(StackUpAngles, GoThroughPartsThatLieOnEachOther) {
    const auto low = Box({0, 0, 0}, {40, 50, 20});
    const auto high = Box({0, 0, 20}, {40, 50, 10});
    Write({Face(low, {0, 0, -1}), Face(low, {0, 0, 1})}, Within(0.1, -0.1));
    Write({Face(high, {0, 0, -1}), Face(high, {0, 0, 1})}, Within(0.05, -0.05));
    const auto result = Solve(Face(low, {0, 0, -1}), Face(high, {0, 0, 1}));
    ASSERT_EQ(result.chain.size(), 3U) << result.problem;
    EXPECT_EQ(result.chain[1].kind, Kind::Contact);
    EXPECT_NEAR(result.nominal, 0.0, 1e-9);
    EXPECT_NEAR(result.highest, Degrees(0.2, 40.0) + Degrees(0.1, 40.0), 1e-6) << "The shorter side tilts more";
    EXPECT_NEAR(result.lowest, -result.highest, 1e-9);

    const auto away = Box({100, 0, 0}, {10, 10, 10});
    EXPECT_NE(Solve(Face(low, {0, 0, 1}), Face(away, {0, 0, 1})).problem.find("touching"), std::string::npos);
}

TEST_F(StackUpAngles, APinTiltsInItsHole) {
    PlateWithTwoHoles();
    FeatureNode pin;
    pin.type = FeatureType::Cylinder;
    pin.origin = {Middle(holes[0]).x, Middle(holes[0]).y, 0.0};
    pin.parameters = {{"radius", 3.9}, {"height", 30.0}};
    const auto shaft = Round(Add(pin));
    Write({holes[0]}, Within(0.1, 0.0, SizeKind::Diameter));
    Write({shaft}, Within(0.0, -0.1, SizeKind::Diameter));
    const auto result = Solve(holes[0], shaft);
    ASSERT_EQ(result.chain.size(), 1U) << result.problem;
    EXPECT_EQ(result.chain[0].kind, Kind::Clearance);
    EXPECT_NEAR(result.highest, Degrees(0.4, 12.0), 1e-6); // 8.1 - 7.7 over the thickness of the plate
}

TEST_F(StackUpAngles, KnowsWhatHasOnlyAnAngle) {
    const auto body = PlateWithTwoHoles();
    const PartFeatures part(session);
    EXPECT_TRUE(HaveOnlyAnAngle(part, Face(body, {0, 0, 1}), Face(body, {1, 0, 0})));
    EXPECT_TRUE(HaveOnlyAnAngle(part, Face(body, {0, 0, 1}), holes[0]));
    EXPECT_FALSE(HaveOnlyAnAngle(part, Face(body, {0, 0, 1}), Face(body, {0, 0, -1})));
    EXPECT_FALSE(HaveOnlyAnAngle(part, Face(body, {1, 0, 0}), holes[0]));
    EXPECT_FALSE(HaveOnlyAnAngle(part, holes[0], holes[1]));
    EXPECT_FALSE(HaveOnlyAnAngle(part, holes[0], {}));
}

TEST_F(StackUpAngles, AreSavedAsText) {
    StackUpSet all;
    StackUp item;
    item.id = all.nextId++;
    item.from = {"body_1", "body_1/face/1", false};
    item.to = {"body_1", "body_1/face/2", false};
    all.items = {item};
    EXPECT_NE(Serialize(all).find("\"version\":1"), std::string::npos) << "Older versions can read distances";
    all.items[0].isAngle = true;
    EXPECT_NE(Serialize(all).find("\"version\":2"), std::string::npos);
    const auto read = ParseStackUps(Serialize(all));
    ASSERT_TRUE(read) << read.error;
    EXPECT_TRUE(read.value.items.at(0).isAngle);
    EXPECT_FALSE(ParseStackUps(R"({"version": 3, "nextId": 1, "items": []})"));
}

} // namespace
