// How far a distance may be off, through sizes, tolerances and touching parts.
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/mbd/stack_up.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <filesystem>
#include <numeric>
#include <string>

namespace {

using namespace spark3d;
using namespace spark3d::mbd;
using document::FeatureNode;
using document::FeatureType;
using Kind = Contributor::Kind;

Size Within(double upper, double lower) {
    Size size;
    size.tolerance = SizeTolerance::Deviation;
    size.upper = upper;
    size.lower = lower;
    return size;
}

class StackUps : public ::testing::Test {
protected:
    std::string Box(const Vec3& origin, const Vec3& size) { return BoxIn(session, origin, size); }
    static std::string BoxIn(document::DocumentSession& in, const Vec3& origin, const Vec3& size) {
        FeatureNode box;
        box.type = FeatureType::Box;
        box.origin = origin;
        box.parameters = {{"dx", size.x}, {"dy", size.y}, {"dz", size.z}};
        const auto made = in.AddFeature(box);
        EXPECT_TRUE(made.ok) << made.error;
        return made.affectedBodyIds.at(0);
    }
    [[nodiscard]] Reference Face(const std::string& body, const Vec3& normal) const { return FaceIn(session, body, normal); }
    static Reference FaceIn(const document::DocumentSession& in, const std::string& body, const Vec3& normal) {
        const PartFeatures part(in);
        for (const auto& face : part.Faces()) {
            const auto* feature = part.Find(face);
            const auto& d = feature->direction;
            if (face.body == body && feature->shape == Feature::Shape::Plane && d.x * normal.x + d.y * normal.y + d.z * normal.z > 0.999) {
                return face;
            }
        }
        ADD_FAILURE() << "No such face";
        return {};
    }
    [[nodiscard]] Reference Round(const std::string& body) const {
        const PartFeatures part(session);
        for (const auto& face : part.Faces()) {
            if (face.body == body && part.Find(face)->shape == Feature::Shape::Cylinder) {
                return face;
            }
        }
        ADD_FAILURE() << "No round face";
        return {};
    }
    int Write(std::vector<Reference> on, decltype(Annotation::content) content) {
        Annotation item;
        item.id = set.nextId++;
        item.on = std::move(on);
        item.content = std::move(content);
        set.items.push_back(item);
        return item.id;
    }
    [[nodiscard]] StackResult Solve(const StackUp& stack) const {
        const PartFeatures part(session);
        return StackModel(session, part, set).Solve(stack);
    }
    [[nodiscard]] StackResult Solve(const Reference& from, const Reference& to) const {
        StackUp stack;
        stack.from = from;
        stack.to = to;
        return Solve(stack);
    }
    /// A plate with a hole of 10 mm at (20, 15).
    std::string Plate() {
        const auto body = Box({0, 0, 0}, {80, 50, 12});
        FeatureNode hole;
        hole.type = FeatureType::Hole;
        hole.targetBodyId = body;
        hole.targetFaceId = Face(body, {0, 0, 1}).item;
        hole.origin = {20.0, 15.0, 12.0};
        hole.parameters = {{"diameter", 10.0}, {"throughAll", 1.0}, {"offsetU", -10.0}, {"offsetV", -20.0}};
        const auto cut = session.AddFeature(hole);
        EXPECT_TRUE(cut.ok) << cut.error;
        const PartFeatures part(session);
        const auto* round = part.Find(Round(body));
        EXPECT_TRUE(round);
        middle = round ? round->point : Vec3{};
        return body;
    }

    document::DocumentSession session;
    AnnotationSet set;
    Vec3 middle{}; // Of the hole
};

TEST_F(StackUps, GapThroughTouchingParts) {
    const auto base = Box({0, 0, 0}, {100, 50, 10});
    const auto low = Box({0, 0, 10}, {20, 50, 20});
    const auto high = Box({40, 0, 10}, {20, 50, 50});
    const int first = Write({Face(low, {0, 0, -1}), Face(low, {0, 0, 1})}, Within(0.1, -0.1));
    const int second = Write({Face(high, {0, 0, 1}), Face(high, {0, 0, -1})}, Within(0.2, 0.0));
    static_cast<void>(base);

    StackUp stack;
    stack.from = Face(low, {0, 0, 1});
    stack.to = Face(high, {0, 0, 1});
    stack.lowest = 29.95;
    stack.highest = 30.25;
    const auto result = Solve(stack);
    ASSERT_EQ(result.problem, "");
    ASSERT_EQ(result.chain.size(), 4U);
    EXPECT_EQ(result.chain[0].annotation, first);
    EXPECT_NEAR(result.chain[0].nominal, -20.0, 1e-6);
    EXPECT_EQ(result.chain[1].kind, Kind::Contact);
    EXPECT_EQ(result.chain[2].kind, Kind::Contact);
    EXPECT_EQ(result.chain[3].annotation, second);
    EXPECT_TRUE(result.notes.empty());

    EXPECT_NEAR(result.nominal, 30.0, 1e-6);
    EXPECT_NEAR(result.lowest, 29.9, 1e-6);
    EXPECT_NEAR(result.highest, 30.3, 1e-6);
    EXPECT_NEAR(result.mean, 30.1, 1e-6);
    EXPECT_NEAR(result.deviation, std::sqrt(2.0) * 0.1 / 3.0, 1e-9);
    EXPECT_NEAR(result.chain[0].worstShare, 0.5, 1e-9);
    EXPECT_NEAR(result.chain[0].statisticalShare, 0.5, 1e-9);
    EXPECT_FALSE(result.fitsWorst);
    EXPECT_TRUE(result.fitsStatistical);
    EXPECT_NEAR(result.shift, 0.0, 1e-6);
    ASSERT_TRUE(result.scale && result.cp && result.cpk && result.rejected && result.simulatedRejected);
    EXPECT_NEAR(*result.scale, 0.75, 1e-6);
    EXPECT_NEAR(*result.cp, 1.0607, 1e-3);
    EXPECT_NEAR(*result.cpk, *result.cp, 1e-6);
    EXPECT_NEAR(*result.rejected, 0.00146, 2e-5);

    // The simulation agrees with the formula, and is the same every time.
    EXPECT_NEAR(result.simulatedLowest, result.statisticalLowest, 0.01);
    EXPECT_NEAR(result.simulatedHighest, result.statisticalHighest, 0.01);
    EXPECT_NEAR(*result.simulatedRejected, *result.rejected, 0.0006);
    EXPECT_EQ(std::accumulate(result.histogram.begin(), result.histogram.end(), 0), 100000);
    EXPECT_EQ(Solve(stack).simulatedLowest, result.simulatedLowest);

    // The other way round it is as far.
    std::swap(stack.from, stack.to);
    EXPECT_NEAR(Solve(stack).lowest, 29.9, 1e-6);

    // Half the tolerance on trial, and evenly spread sizes.
    stack.tried[result.chain[3].key] = 0.05;
    EXPECT_NEAR(Solve(stack).highest, 30.15, 1e-6);
    stack.tried.clear();
    stack.spread = Spread::Even;
    EXPECT_NEAR(Solve(stack).deviation, std::sqrt(2.0) * 0.1 / std::sqrt(3.0), 1e-9);
    stack.spread = Spread::Triangle;
    const auto triangle = Solve(stack);
    EXPECT_NEAR(triangle.deviation, std::sqrt(2.0) * 0.1 / std::sqrt(6.0), 1e-9);
    EXPECT_GE(triangle.histogramFrom, 29.9);
    stack.spread = Spread::Normal;
    stack.capability = 2.0;
    EXPECT_NEAR(Solve(stack).deviation, std::sqrt(2.0) * 0.1 / 6.0, 1e-9);

    const auto csv = ReportCsv(stack, result);
    EXPECT_NE(csv.find("Worst case,29.9,30.3"), std::string::npos) << csv;
    EXPECT_NE(csv.find("Wanted,29.95,30.25"), std::string::npos) << csv;
}

TEST_F(StackUps, ModelDistancesFillTheGaps) {
    const auto body = Box({0, 0, 0}, {80, 50, 12});
    const auto left = Face(body, {-1, 0, 0});
    const auto right = Face(body, {1, 0, 0});
    auto result = Solve(left, right);
    ASSERT_EQ(result.chain.size(), 1U) << result.problem;
    EXPECT_EQ(result.chain[0].kind, Kind::Model);
    EXPECT_TRUE(result.chain[0].open);
    EXPECT_EQ(result.notes.size(), 2U);
    EXPECT_NEAR(result.nominal, 80.0, 1e-6);
    EXPECT_NEAR(result.highest, 80.0, 1e-6);
    set.general = GeneralTolerance::Medium;
    result = Solve(left, right);
    EXPECT_FALSE(result.chain[0].open);
    EXPECT_NEAR(result.highest, 80.3, 1e-6);
    // A reference size says nothing about the limits.
    Size size = Within(1.0, -1.0);
    size.tolerance = SizeTolerance::Reference;
    Write({left, right}, size);
    EXPECT_NEAR(Solve(left, right).highest, 80.3, 1e-6);
}

TEST_F(StackUps, HolesByTheirPositionTolerance) {
    const auto body = Plate();
    const auto left = Face(body, {-1, 0, 0});
    const auto hole = Round(body);
    Write({left}, drawing::Sign{drawing::Datum{"A"}});
    drawing::GeometricTolerance position;
    position.diameter = true;
    position.value = "0.2";
    position.datums = {"A"};
    Write({hole}, drawing::Sign{position});
    auto result = Solve(left, hole);
    ASSERT_EQ(result.problem, "");
    EXPECT_NEAR(result.nominal, middle.x, 1e-6);
    EXPECT_NEAR(result.highest - result.nominal, 0.1, 1e-6);
    EXPECT_TRUE(result.notes.empty());

    // With (M), a larger hole may be further off.
    std::get<drawing::GeometricTolerance>(std::get<drawing::Sign>(set.items[1].content)).value = "0.2(M)";
    Size diameter = Within(0.1, 0.0);
    diameter.kind = SizeKind::Diameter;
    Write({hole}, diameter);
    result = Solve(left, hole);
    EXPECT_NEAR(result.highest - result.nominal, 0.15, 1e-6);

    // An exact size alone leaves the place open.
    set.items.erase(set.items.begin(), set.items.begin() + 2);
    Size exact;
    exact.tolerance = SizeTolerance::Exact;
    Write({left, hole}, exact);
    result = Solve(left, hole);
    ASSERT_EQ(result.problem, "");
    EXPECT_FALSE(result.notes.empty());
}

TEST_F(StackUps, OneToleranceForSeveralHolesCountsForEach) {
    const auto body = Box({0, 0, 0}, {80, 50, 12});
    for (const double v : {-20.0, 20.0}) {
        FeatureNode hole;
        hole.type = FeatureType::Hole;
        hole.targetBodyId = body;
        hole.targetFaceId = Face(body, {0, 0, 1}).item;
        hole.parameters = {{"diameter", 8.0}, {"throughAll", 1.0}, {"offsetV", v}};
        ASSERT_TRUE(session.AddFeature(hole).ok);
    }
    std::vector<Reference> holes;
    {
        const PartFeatures part(session);
        for (const auto& face : part.Faces()) {
            if (part.Find(face)->shape == Feature::Shape::Cylinder) {
                holes.push_back(face);
            }
        }
    }
    ASSERT_EQ(holes.size(), 2U);
    Write({Face(body, {-1, 0, 0})}, drawing::Sign{drawing::Datum{"A"}});
    drawing::GeometricTolerance position;
    position.diameter = true;
    position.value = "0.2(M)";
    position.datums = {"A"};
    Write({holes[0]}, drawing::Sign{position});
    EXPECT_TRUE(!Solve(holes[0], holes[1]).notes.empty()) << "Nothing is written on the second hole";
    set.items.back().also = {holes[1]};
    Size diameter = Within(0.1, 0.0);
    diameter.kind = SizeKind::Diameter;
    Write({holes[0]}, diameter);
    set.items.back().also = {holes[1]};
    const auto result = Solve(holes[0], holes[1]);
    ASSERT_EQ(result.problem, "");
    EXPECT_NEAR(result.nominal, 40.0, 1e-6);
    EXPECT_NEAR(result.highest - result.nominal, 0.3, 1e-6) << "Half of 0.2 and of the 0.1 from the diameter, for each hole";
    EXPECT_TRUE(result.notes.empty());
}

TEST_F(StackUps, DatumWithAToleranceOfItsOwn) {
    const auto body = Plate();
    const auto left = Face(body, {-1, 0, 0});
    const auto hole = Round(body);
    Write({left}, drawing::Sign{drawing::Datum{"A"}});
    Write({hole}, drawing::Sign{drawing::Datum{"B"}});
    drawing::GeometricTolerance position;
    position.diameter = true;
    position.value = "0.2";
    position.datums = {"A"};
    Write({hole}, drawing::Sign{position});
    const auto result = Solve(left, hole);
    ASSERT_EQ(result.problem, "");
    EXPECT_NEAR(result.highest - result.nominal, 0.1, 1e-6);
}

TEST_F(StackUps, PinInAHoleCanMove) {
    const auto plate = Plate();
    FeatureNode pin;
    pin.type = FeatureType::Cylinder;
    pin.origin = {middle.x, middle.y, 0.0};
    pin.parameters = {{"radius", 4.9}, {"height", 30.0}};
    const auto made = session.AddFeature(pin);
    ASSERT_TRUE(made.ok) << made.error;
    const auto shaft = Round(made.affectedBodyIds.at(0));
    const auto hole = Round(plate);
    const auto left = Face(plate, {-1, 0, 0});
    Write({left, hole}, Within(0.1, -0.1));
    Size diameter = Within(0.1, 0.0);
    diameter.kind = SizeKind::Diameter;
    Write({hole}, diameter);
    diameter.upper = 0.0;
    diameter.lower = -0.1;
    Write({shaft}, diameter);
    const auto result = Solve(left, shaft);
    ASSERT_EQ(result.chain.size(), 2U) << result.problem;
    EXPECT_EQ(result.chain[1].kind, Kind::Clearance);
    EXPECT_EQ(result.chain[1].spread, Spread::Even);
    EXPECT_FALSE(result.chain[1].open);
    EXPECT_NEAR(result.chain[1].limits.upper, 0.2, 1e-6); // Half of 10.1 - 9.7
    EXPECT_NEAR(result.highest - result.nominal, 0.3, 1e-6);
    EXPECT_NE(Solve(hole, shaft).problem, "") << "They have one axis";
}

TEST_F(StackUps, SizesComeWithThePartsOfAnAssembly) {
    const auto folder = std::filesystem::temp_directory_path() / "spark3d_stack_up";
    std::filesystem::create_directories(folder);
    const auto path = folder / "block.spark3d";
    {
        document::DocumentSession part;
        const auto body = BoxIn(part, {0, 0, 0}, {30, 20, 10});
        AnnotationSet own;
        Annotation item;
        item.id = own.nextId++;
        item.on = {FaceIn(part, body, {0, 0, -1}), FaceIn(part, body, {0, 0, 1})};
        item.content = Within(0.05, -0.05);
        own.items = {item};
        ASSERT_TRUE(part.SetRecord(kAnnotationsRecord, Serialize(own)).ok);
        ASSERT_TRUE(document::SaveDocument(part.ExportState(), path).ok);
    }
    document::ComponentLibrary library;
    std::vector<std::string> bodies;
    for (const double height : {0.0, 10.0, 20.0}) {
        FeatureNode node;
        node.type = FeatureType::Component;
        node.componentFile = document::ComponentFileName(path);
        node.component = library.Load(node.componentFile);
        node.plane = document::PlaceFromAngles({0, 0, height}, {});
        const auto made = session.AddFeature(node);
        ASSERT_TRUE(made.ok) << made.error;
        bodies.push_back(made.affectedBodyIds.at(0));
    }
    const auto result = Solve(Face(bodies[0], {0, 0, -1}), Face(bodies[2], {0, 0, 1}));
    ASSERT_EQ(result.chain.size(), 5U) << result.problem;
    EXPECT_NEAR(result.nominal, 30.0, 1e-6);
    EXPECT_NEAR(result.highest, 30.15, 1e-6);
    EXPECT_NEAR(result.statisticalHighest, 30.0 + 0.05 * std::sqrt(3.0), 1e-6);
    EXPECT_NE(result.chain[0].key, result.chain[2].key);
    std::filesystem::remove_all(folder);
}

TEST_F(StackUps, SaysWhyThereIsNoChain) {
    const auto a = Box({0, 0, 0}, {10, 10, 10});
    const auto b = Box({20, 0, 5}, {10, 10, 10});
    EXPECT_NE(Solve(Face(a, {1, 0, 0}), Face(b, {-1, 0, 0})).problem.find("touch"), std::string::npos);
    EXPECT_NE(Solve(Face(a, {1, 0, 0}), Face(a, {0, 1, 0})).problem.find("parallel"), std::string::npos);
    EXPECT_NE(Solve(Face(a, {1, 0, 0}), Face(a, {1, 0, 0})).problem, "");
    EXPECT_NE(Solve({}, Face(a, {1, 0, 0})).problem, "");
    // A size between them, written in the assembly, joins them.
    Write({Face(a, {1, 0, 0}), Face(b, {-1, 0, 0})}, Within(0.5, -0.5));
    EXPECT_NEAR(Solve(Face(a, {1, 0, 0}), Face(b, {-1, 0, 0})).highest, 10.5, 1e-6);
}

TEST_F(StackUps, AreSavedAsText) {
    StackUpSet all;
    StackUp item;
    item.id = all.nextId++;
    item.name = "Gap \"A\"";
    item.from = {"body_1", "body_1/face/1", false};
    item.to = {"body_2", "body_2/edge/1", true};
    item.lowest = 0.1;
    item.spread = Spread::Even;
    item.capability = 1.33;
    item.tried = {{"annotation:3", 0.02}};
    all.items = {item};
    const auto read = ParseStackUps(Serialize(all));
    ASSERT_TRUE(read) << read.error;
    EXPECT_EQ(Serialize(read.value), Serialize(all));
    EXPECT_EQ(read.value.Find(1)->to, item.to);
    EXPECT_FALSE(read.value.Find(1)->highest);
    EXPECT_TRUE(ParseStackUps("").value.items.empty());
    EXPECT_FALSE(ParseStackUps("{"));
    EXPECT_FALSE(ParseStackUps(R"({"version": 3})"));
}

} // namespace
