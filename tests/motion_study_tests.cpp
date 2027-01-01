// Motion studies of whole documents: what they save, and that the assembly moves as it should.
#include "spark3d/document/component.hpp"
#include "spark3d/document/component_copy.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/motion/live_motion.hpp"
#include "spark3d/motion/run_motion.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <numbers>
#include <thread>

namespace {

namespace fs = std::filesystem;
namespace param = spark3d::document::param;
using namespace spark3d::motion;
using spark3d::assembly::ConstraintKind;
using spark3d::document::DocumentSession;
using spark3d::document::FeatureNode;
using spark3d::document::FeatureType;

constexpr double kSteel = 7850.0;
double Steel(const std::string& /*bodyId*/) { return kSteel; }

/// A grounded block of 20 mm, and a bar of 100 x 10 x 10 mm that hangs on the axis through its middle, along Y.
class MotionStudyTest : public ::testing::Test {
protected:
    void SetUp() override {
        const auto* test = ::testing::UnitTest::GetInstance()->current_test_info();
        folder = fs::temp_directory_path() / (std::string("spark3d_motion_") + test->name());
        fs::remove_all(folder);
        fs::create_directories(folder);
        Place(SaveBox("block", 20, 20, 20), {-10, -30, -10}, true);
        bar = SaveBox("bar", 100, 10, 10);
        Place(bar, {0, 0, -5}, false);
        FeatureNode hinge;
        hinge.type = FeatureType::Constraint;
        hinge.toolBodyId = "body_1";
        hinge.toolFaceId = Face("body_1", {0, -1, 0});
        hinge.targetBodyId = "body_2";
        hinge.parameters = {{param::kKind, static_cast<double>(ConstraintKind::Rotational)}, {param::kAsBuilt, 1.0}};
        const auto added = session.AddFeature(hinge);
        ASSERT_TRUE(added.ok) << added.error;
        joint = session.ListFeatures().back().id;
    }
    void TearDown() override { fs::remove_all(folder); }

    [[nodiscard]] fs::path SaveBox(const std::string& name, double x, double y, double z) const {
        DocumentSession part;
        FeatureNode f;
        f.type = FeatureType::Box;
        f.parameters = {{param::kDx, x}, {param::kDy, y}, {param::kDz, z}};
        EXPECT_TRUE(part.AddFeature(f).ok);
        const auto path = folder / (name + ".spark3d");
        const auto saved = spark3d::document::SaveDocument(part.ExportState(), path);
        EXPECT_TRUE(saved.ok) << saved.error;
        return path;
    }

    void Place(const fs::path& path, Vec3 at, bool grounded) {
        FeatureNode f;
        f.type = FeatureType::Component;
        f.componentFile = spark3d::document::ComponentFileName(path);
        f.component = library.Load(f.componentFile);
        f.plane.origin = at;
        f.parameters[param::kGrounded] = grounded ? 1.0 : 0.0;
        const auto added = session.AddFeature(f);
        ASSERT_TRUE(added.ok) << added.error;
    }

    [[nodiscard]] std::string Face(const std::string& body, Vec3 normal) const {
        for (const auto& face : session.ListFaces(body)) {
            const auto& n = face.info.normal;
            if (n.x * normal.x + n.y * normal.y + n.z * normal.z > 0.99) {
                return face.id;
            }
        }
        ADD_FAILURE() << "no such face";
        return {};
    }

    [[nodiscard]] MotionResult Move(const MotionStudy& study) const {
        auto scene = SceneOf(session, study, Steel);
        EXPECT_TRUE(scene) << scene.error;
        if (!scene) {
            return {};
        }
        auto result = RunMotion(std::move(scene.value), study.seconds);
        EXPECT_TRUE(result) << result.error;
        return std::move(result.value);
    }

    [[nodiscard]] static double Kg() { return kSteel * 1.0e-9 * 100 * 10 * 10; }

    fs::path folder;
    fs::path bar;
    spark3d::document::ComponentLibrary library;
    DocumentSession session;
    std::string joint;
};

TEST_F(MotionStudyTest, ABarSwingsOnItsHinge) {
    auto study = NewStudy({}, session);
    EXPECT_EQ(study.name, "Motion 1");
    study.seconds = 1.0;
    const auto result = Move(study);
    ASSERT_EQ(result.moments.size(), 61U);
    // From level to upright: speed by the energy, w² = 3 g / L.
    double fastest = 0.0;
    double lowest = 0.0;
    for (const auto& moment : result.moments) {
        fastest = std::max(fastest, std::hypot(moment.bodies[1].spin.x, moment.bodies[1].spin.y, moment.bodies[1].spin.z));
        lowest = std::min(lowest, moment.bodies[1].center.z);
    }
    const double expected = std::sqrt(3.0 * 9.80665 / 0.1) * 180.0 / std::numbers::pi;
    EXPECT_NEAR(fastest, expected, expected * 0.02);
    EXPECT_NEAR(lowest, -50.0, 1.0);
    // Hanging down, a hinge carries 2.5 times the weight of the bar that swung there from level.
    const auto curves = CurvesOf(result);
    const auto force = std::find_if(curves.begin(), curves.end(), [](const auto& c) { return c.of == Curve::Of::JointForce; });
    ASSERT_NE(force, curves.end());
    EXPECT_NEAR(*std::max_element(force->values.begin(), force->values.end()), 2.5 * Kg() * 9.80665, 0.1);
    const auto words = InWords(result);
    ASSERT_FALSE(words.empty());
    EXPECT_NE(words.front().find("carries the most"), std::string::npos) << words.front();
    const auto table = ToCsv(result, curves);
    EXPECT_EQ(std::count(table.begin(), table.end(), '\n'), 62);
}

TEST_F(MotionStudyTest, AMotorTurnsTheJointAndSaysWhatItNeeds) {
    auto study = NewStudy({}, session);
    study.hasGravity = false;
    study.seconds = 1.0;
    Driver motor;
    motor.jointId = joint;
    motor.value = 30.0; // rpm, so half a turn in a second, less a gentle start
    NameDriver(study, motor);
    EXPECT_EQ(motor.name, "Motor 1");
    study.drivers.push_back(motor);
    const auto result = Move(study);
    ASSERT_FALSE(result.moments.empty());
    EXPECT_NEAR(std::abs(result.moments.back().holds.front().turn), 180.0, 6.0);
    study.hasGravity = true;
    study.drivers.front().value = 0.0; // Holds the bar level
    const auto held = Move(study);
    ASSERT_FALSE(held.moments.empty());
    EXPECT_NEAR(std::abs(held.moments.back().motors.front().effort), Kg() * 9.80665 * 0.05, 0.002);
}

TEST_F(MotionStudyTest, ForcesAndSpringsHoldOnToFaces) {
    auto study = NewStudy({}, session);
    study.seconds = 0.5;
    Driver force;
    force.kind = Driver::Kind::Force;
    force.bodyId = "body_2";
    force.itemId = Face("body_2", {0, 0, -1}); // Below the middle, pushing up into the bar
    force.value = Kg() * 9.80665;
    study.drivers.push_back(force);
    const auto level = Move(study);
    ASSERT_FALSE(level.moments.empty());
    EXPECT_NEAR(level.moments.back().bodies[1].center.z, 0.0, 0.2) << "the force carries the bar";

    study.drivers.clear();
    study.seconds = 4.0;
    Driver spring;
    spring.kind = Driver::Kind::Spring;
    spring.name = "Spring 1";
    spring.bodyId = "body_2";
    spring.itemId = Face("body_2", {0, 0, 1});
    spring.place = {50.0, 5.0, 105.0};
    spring.newtonPerMm = 1.0;
    spring.damping = 0.05;
    study.drivers.push_back(spring);
    const auto hanging = Move(study);
    ASSERT_FALSE(hanging.moments.empty());
    EXPECT_NEAR(hanging.moments.back().springs.front(), Kg() * 9.80665, 0.02);

    study.drivers.front().itemId = "body_2/face/f99";
    const auto lost = SceneOf(session, study, Steel);
    EXPECT_FALSE(lost);
    EXPECT_NE(lost.error.find("Spring 1 has lost its place"), std::string::npos) << lost.error;
}

TEST_F(MotionStudyTest, AFallingPartLandsOnTheFloor) {
    ASSERT_TRUE(session.RemoveFeature(joint).ok);
    auto study = NewStudy({}, session);
    study.seconds = 1.5;
    study.hasFloor = true;
    study.floorDrop = 50.0; // Below the block, which reaches down to -10
    const auto result = Move(study);
    ASSERT_FALSE(result.moments.empty());
    EXPECT_NEAR(result.At(0.05).bodies[1].center.z, -0.5 * 9806.65 * 0.05 * 0.05, 1.5);
    EXPECT_NEAR(result.moments.back().bodies[1].center.z, -55.0, 1.5);
}

TEST_F(MotionStudyTest, NothingInTheDocumentChanges) {
    const auto before = session.ListFeatures()[1].plane;
    const auto serial = spark3d::document::SerializeDocument(session.ExportState());
    auto study = NewStudy({}, session);
    study.seconds = 0.3;
    const auto result = Move(study);
    ASSERT_FALSE(result.moments.empty());
    EXPECT_EQ(spark3d::document::SerializeDocument(session.ExportState()).value, serial.value);
    // At the beginning nothing has moved, so putting everything back is exact.
    EXPECT_TRUE(result.model.PlacesAt(result.moments.front()).empty());
    const auto places = result.model.PlacesAt(result.moments.back());
    ASSERT_EQ(places.size(), 1U);
    ASSERT_TRUE(session.SetComponentPlaces(places).ok);
    const auto kept = session.ListFeatures()[1].plane;
    EXPECT_NEAR(kept.origin.x, places[0].place.origin.x, 0.05);
    EXPECT_NEAR(kept.origin.z, places[0].place.origin.z, 0.05);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(session.ListFeatures()[1].plane, before);
}

TEST_F(MotionStudyTest, StudiesAreSavedInTheDocument) {
    MotionBook book;
    auto study = NewStudy(book, session);
    study.down = {1.0, 0.0, 0.0};
    study.released = {joint};
    Driver motor;
    motor.jointId = joint;
    motor.drive = Motor::Drive::Position;
    motor.value = 90.0;
    motor.until = 2.0;
    NameDriver(study, motor);
    study.drivers.push_back(motor);
    Driver force;
    force.kind = Driver::Kind::Force;
    force.bodyId = "body_2";
    force.itemId = Face("body_2", {0, 0, 1});
    force.alongFace = false;
    force.turnsWithPart = true;
    NameDriver(study, force);
    study.drivers.push_back(force);
    book.studies.push_back(study);
    EXPECT_EQ(NewStudy(book, session).name, "Motion 2");
    ASSERT_TRUE(session.SetRecord(kMotionRecord, ToJson(book)).ok);
    const auto text = spark3d::document::SerializeDocument(session.ExportState());
    ASSERT_TRUE(text) << text.error;
    const auto state = spark3d::document::ParseDocument(text.value);
    ASSERT_TRUE(state) << state.error;
    DocumentSession again;
    ASSERT_TRUE(again.LoadState(state.value).ok);
    const auto read = BookFromJson(again.Record(kMotionRecord));
    ASSERT_TRUE(read) << read.error;
    EXPECT_EQ(read.value, book);
}

TEST_F(MotionStudyTest, DamagedStudiesAreRefused) {
    EXPECT_TRUE(BookFromJson("").value.studies.empty());
    for (const char* text : {"{", "[]", R"({"studies":[{"seconds":"long"}]})", R"({"studies":[{"seconds":1e9}]})", R"({"version":9,"studies":[]})",
                             R"({"studies":[{"down":[0]}]})", R"({"studies":[{"down":[0,0,0]}]})", R"({"studies":[{"drivers":[{"value":1e300}]}]})"}) {
        const auto read = BookFromJson(text);
        EXPECT_FALSE(read) << text;
        EXPECT_FALSE(read.error.empty()) << text;
    }
}

TEST_F(MotionStudyTest, ItSaysWhyNothingMoves) {
    auto rigid = *session.GetFeature(joint);
    rigid.parameters[param::kKind] = static_cast<double>(ConstraintKind::Rigid);
    ASSERT_TRUE(session.UpdateFeature(rigid).ok);
    const auto stuck = SceneOf(session, NewStudy({}, session), Steel);
    EXPECT_FALSE(stuck);
    EXPECT_NE(stuck.error.find("Nothing can move"), std::string::npos) << stuck.error;
}

TEST_F(MotionStudyTest, FreePartsMoveInRealTimeAndCanBeHeld) {
    auto scene = SceneOf(session, NewStudy({}, session), Steel, true);
    ASSERT_TRUE(scene) << scene.error;
    auto live = LiveMotion::Start(std::move(scene.value));
    ASSERT_TRUE(live) << live.error;
    EXPECT_FALSE(live.value->Grab("body_1", {})) << "a grounded part stays";
    const auto waitFor = [&](const auto& reached) {
        for (int i = 0; i < 400; ++i) {
            const auto places = live.value->Places();
            if (!places.empty() && reached(places.front().place)) {
                return true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return false;
    };
    EXPECT_TRUE(waitFor([](const auto& place) { return place.xDir.z < -0.9; })) << "the bar falls";
    // Pulls its end up
    ASSERT_TRUE(live.value->Grab("body_2", {0.0, 5.0, -100.0}));
    live.value->PullTo({100.0, 5.0, 20.0});
    EXPECT_TRUE(waitFor([](const auto& place) { return place.xDir.x > 0.9; }));
    live.value->SetPaused(true);
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    const auto still = live.value->Places();
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    ASSERT_EQ(still.size(), live.value->Places().size());
    EXPECT_EQ(still.front().place, live.value->Places().front().place);
    EXPECT_TRUE(live.value->Error().empty());
}

TEST(ConvexPieces, AnAngleIsDividedAndABlockIsNot) {
    const auto block = spark3d::kernel::KernelAdapter::MakeBox(20, 30, 40);
    ASSERT_TRUE(block) << block.error;
    EXPECT_EQ(ConvexPieces(block.value).size(), 1U);
    const auto cut = spark3d::kernel::KernelAdapter::MakeBox(50, 50, 50, {5, 5, -1});
    const auto angle = spark3d::kernel::KernelAdapter::Boolean(block.value, cut.value, spark3d::kernel::BooleanOp::Cut);
    ASSERT_TRUE(angle) << angle.error;
    EXPECT_GE(ConvexPieces(angle.value).size(), 2U);
}

} // namespace
