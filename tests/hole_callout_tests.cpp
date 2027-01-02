// One size that says all about a hole, in the model, in the inspection list, and in files.
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/mbd/characteristics.hpp"
#include "spark3d/mbd/checks.hpp"
#include "spark3d/mbd/control_check.hpp"
#include "spark3d/mbd/hole_callout.hpp"
#include "spark3d/mbd/qif_file.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

using namespace spark3d;
using namespace spark3d::mbd;
namespace param = document::param;

constexpr double kBore = static_cast<double>(kernel::HoleType::Counterbore);
constexpr double kSink = static_cast<double>(kernel::HoleType::Countersink);

/// A plate of 100 x 60 x 20 for holes from above.
class HoleCallouts : public ::testing::Test {
protected:
    HoleCallouts() {
        document::FeatureNode plate;
        plate.type = document::FeatureType::Box;
        plate.parameters = {{"dx", 100.0}, {"dy", 60.0}, {"dz", 20.0}};
        body = session.AddFeature(plate).affectedBodyIds.at(0);
    }

    [[nodiscard]] Reference Top() const {
        const PartFeatures part(session);
        for (const auto& face : part.Faces()) {
            if (part.Find(face)->shape == Feature::Shape::Plane && part.Find(face)->direction.z > 0.999 && part.Find(face)->point.z > 19.9) {
                return face;
            }
        }
        ADD_FAILURE() << "No top";
        return {};
    }
    /// Makes one and returns its narrowest wall.
    Reference Drill(double x, double y, std::map<std::string, double> parameters) {
        document::FeatureNode hole;
        hole.type = document::FeatureType::Hole;
        hole.targetBodyId = body;
        hole.targetFaceId = Top().item;
        hole.parameters = std::move(parameters);
        hole.parameters[param::kOffsetU] = 30.0 - y; // From the middle of the face
        hole.parameters[param::kOffsetV] = x - 50.0;
        const auto made = session.AddFeature(hole);
        EXPECT_TRUE(made.ok) << made.error;
        return Wall(x, y);
    }
    [[nodiscard]] Reference Wall(double x, double y) const {
        const PartFeatures part(session);
        const Feature* best = nullptr;
        Reference out;
        for (const auto& face : part.Faces()) {
            const auto* f = part.Find(face);
            if (f->shape == Feature::Shape::Cylinder && std::hypot(f->point.x - x, f->point.y - y) < 1.0e-6 && (!best || f->radius < best->radius)) {
                best = f;
                out = face;
            }
        }
        EXPECT_NE(best, nullptr) << "No hole at " << x << ", " << y;
        return out;
    }
    Annotation& Write(const Reference& on) {
        Annotation item;
        item.id = set.nextId++;
        item.on = {on};
        Size size;
        size.kind = SizeKind::Diameter;
        size.wholeHole = true;
        item.content = size;
        set.items.push_back(item);
        return set.items.back();
    }

    document::DocumentSession session;
    std::string body;
    AnnotationSet set;
};

TEST_F(HoleCallouts, SayDepthCounterboreAndEqualOnes) {
    const std::map<std::string, double> bore{{"kind", kBore}, {"diameter", 9.0}, {"throughAll", 1.0}, {"headDiameter", 15.0}, {"headDepth", 8.5}};
    const auto one = Drill(20, 20, bore);
    Drill(40, 20, bore);
    auto deeper = bore;
    deeper["headDepth"] = 10.0;
    Drill(60, 20, deeper);
    Drill(80, 20, {{"kind", 0.0}, {"diameter", 9.0}, {"throughAll", 1.0}});
    const PartFeatures part(session);
    const auto equal = EqualHoles(one, part);
    ASSERT_EQ(equal.size(), 1U) << "The others have another counterbore or none";
    EXPECT_NEAR(part.Find(equal[0])->point.x, 40.0, 1e-6);
    auto& item = Write(one);
    item.also = equal;
    EXPECT_EQ(Describe(item, part), "2X \u00d89 THRU \u2334\u00d815 \u21a78.5");
    EXPECT_NE(WholeHoleOf(item, part), nullptr);
    EXPECT_EQ(FacesOfHole(one, part).size(), 3U) << "Both walls and the step";
    EXPECT_EQ(EqualHoles(Top(), part).size(), 0U);

    const auto saved = Parse(Serialize(set));
    ASSERT_TRUE(saved) << saved.error;
    EXPECT_EQ(std::get<Size>(saved.value.items[0].content), std::get<Size>(item.content));
    const auto shown = Shown(set, part);
    EXPECT_EQ(shown.size(), 1U);
}

TEST_F(HoleCallouts, ArrowsEndAtTheOuterRim) {
    struct Case {
        std::map<std::string, double> hole;
        double radius;
    };
    const std::vector<Case> cases{{{{"kind", kBore}, {"diameter", 6.6}, {"throughAll", 1.0}, {"headDiameter", 11.0}, {"headDepth", 6.5}}, 5.5},
                                  {{{"kind", kSink}, {"diameter", 5.5}, {"throughAll", 1.0}, {"headDiameter", 12.0}, {"headAngleDeg", 90.0}}, 6.0},
                                  {{{"kind", 0.0}, {"diameter", 8.0}, {"throughAll", 1.0}}, 4.0}};
    const PartFeatures before(session);
    const double top = before.Find(Top())->point.z;
    double x = 20.0;
    for (const auto& [hole, radius] : cases) {
        const auto wall = Drill(x, 20, hole);
        const PartFeatures part(session);
        auto& item = Write(wall);
        Place(item, part, {{0.0, 0.0, 1.0}, {0.0, 1.0, 0.0}}, set.textHeight, {});
        const auto shown = Shown(set, part).back();
        EXPECT_NEAR(std::hypot(shown.tip.x - x, shown.tip.y - 20.0), radius, 1.0e-3);
        EXPECT_NEAR(shown.tip.z, top, 1.0e-6);
        EXPECT_NEAR(shown.at.z, top, 1.0e-6) << "All of it is drawn at the height of its text";
        EXPECT_EQ(RimOfHole(item, shown.at, part).has_value(), hole.contains("headDiameter"));
        if (hole.contains("headDiameter")) {
            EXPECT_GT((shown.at.x - x) * (shown.tip.x - x) + (shown.at.y - 20.0) * (shown.tip.y - 20.0), 0.0) << "On the side of the text";
        }
        x += 25.0;
    }
}

TEST_F(HoleCallouts, TolerancesSayForHowManyHolesTheyAre) {
    const std::map<std::string, double> plain{{"kind", 0.0}, {"diameter", 8.0}, {"throughAll", 1.0}};
    const auto one = Drill(20, 20, plain);
    Drill(60, 20, plain);
    const PartFeatures part(session);
    Annotation item;
    item.id = set.nextId++;
    item.on = {one};
    item.content = drawing::Sign(drawing::GeometricTolerance{drawing::Characteristic::Position, true, "0.1", {"A"}});
    Place(item, part, {}, set.textHeight, {});
    set.items.push_back(item);
    const auto written = [&]() {
        const auto labels = drawing::DrawAnnotation(Shown(set, part).back()).labels;
        return std::any_of(labels.begin(), labels.end(), [](const auto& label) { return label.text == "2X"; });
    };
    EXPECT_FALSE(written());
    set.items.back().also = EqualHoles(one, part);
    EXPECT_TRUE(written());
    EXPECT_EQ(Describe(set.items.back(), part), "2X \u00d80.1 | A");
}

TEST_F(HoleCallouts, HolesThatBecameDifferentAreNoLongerCounted) {
    const std::map<std::string, double> bore{{"kind", kBore}, {"diameter", 6.0}, {"depth", 16.0}, {"headDiameter", 12.0}, {"headDepth", 6.0}};
    const auto one = Drill(20, 20, bore);
    const std::string first = session.ListFeatures().back().id;
    Drill(60, 20, bore);
    Write(one).also = EqualHoles(one, PartFeatures(session));
    NumberCharacteristics(set);
    EXPECT_EQ(Describe(set.items[0], PartFeatures(session)), "2X \u00d86 \u21a716 \u2334\u00d812 \u21a76");
    const auto differing = [&]() {
        const auto found = Check(set, PartFeatures(session));
        return std::count_if(found.begin(), found.end(), [](const auto& each) { return each.text.find("no longer like this one") != std::string::npos; });
    };
    EXPECT_EQ(differing(), 0);

    ASSERT_TRUE(session.SetParameter(first, "headDepth", 8.0).ok);
    const PartFeatures part(session);
    EXPECT_EQ(Describe(set.items[0], part), "\u00d86 \u21a716 \u2334\u00d812 \u21a78") << "The second still has 6";
    const auto list = CharacteristicsOf(set, part);
    EXPECT_TRUE(std::all_of(list.begin(), list.end(), [](const auto& each) { return each.places == 1; }));
    const auto text = QifText(list, set, part, {}, "Holes");
    EXPECT_EQ(text.find("1.1 (2)"), std::string::npos);
    const auto other = Wall(60, 20);
    const auto control = CheckControl(set, part);
    const auto open = std::find_if(control.begin(), control.end(), [&](const auto& each) { return each.face == other; });
    ASSERT_NE(open, control.end());
    EXPECT_NE(open->control, Control::Fully) << "Nothing says its size any more";
    EXPECT_EQ(differing(), 1);

    ASSERT_TRUE(session.SetParameter(first, "headDepth", 6.0).ok);
    EXPECT_EQ(Describe(set.items[0], PartFeatures(session)).substr(0, 2), "2X") << "They are equal again";
}

TEST_F(HoleCallouts, ListHasALineForEachThingToMeasure) {
    const auto sink = Drill(30, 30, {{"kind", kSink}, {"diameter", 6.0}, {"depth", 12.0}, {"headDiameter", 12.0}, {"headAngleDeg", 90.0}});
    const auto threaded = Drill(70, 30, {{"kind", 0.0}, {"diameter", 8.0}, {"depth", 16.0}, {"tapped", 1.0}, {"pitch", 1.25}, {"threadDepth", 12.0}});
    const PartFeatures part(session);
    EXPECT_EQ(Describe(Write(sink), part), "\u00d86 \u21a712 \u2335\u00d812 X 90\u00b0");
    EXPECT_NE(Describe(Write(threaded), part).find("M8"), std::string::npos) << Describe(set.items.back(), part);
    NumberCharacteristics(set);
    const auto list = CharacteristicsOf(set, part);
    std::vector<std::string> numbers;
    std::vector<double> values;
    for (const auto& one : list) {
        numbers.push_back(one.number);
        values.push_back(one.nominal.value_or(-1.0));
    }
    ASSERT_GE(list.size(), 7U);
    EXPECT_EQ(std::vector<std::string>(numbers.begin(), numbers.begin() + 4), (std::vector<std::string>{"1.1", "1.2", "1.3", "1.4"}));
    EXPECT_NEAR(values[0], 6.0, 1e-6);
    EXPECT_NEAR(values[1], 12.0, 1e-6);
    EXPECT_NEAR(values[2], 12.0, 1e-6);
    EXPECT_NEAR(values[3], 90.0, 1e-6);
    const auto text = QifText(list, set, part, {{"Part Number", "P-2"}}, "Holes");
    EXPECT_NE(text.find("<Designator>1.4</Designator>"), std::string::npos);
    if (const char* folder = std::getenv("SPARK3D_KEEP_QIF")) {
        std::ofstream(std::filesystem::path(folder) / "holes.qif") << text;
    }
}

TEST_F(HoleCallouts, ACalloutHoldsTheStepsOfItsHole) {
    const auto bore = Drill(20, 20, {{"kind", kBore}, {"diameter", 9.0}, {"throughAll", 1.0}, {"headDiameter", 15.0}, {"headDepth", 8.5}});
    Write(bore);
    const PartFeatures part(session);
    const auto step = StepOfHole(bore, Feature::Shape::Cylinder, part);
    ASSERT_TRUE(step);
    const auto of = [&](const Reference& face) {
        const auto all = CheckControl(set, part);
        return std::find_if(all.begin(), all.end(), [&](const auto& one) { return one.face == face; })->control;
    };
    EXPECT_EQ(of(bore), Control::Partly) << "Its place is not given yet";
    EXPECT_EQ(of(*step), of(bore));
    EXPECT_FALSE(StepOfHole(bore, Feature::Shape::Cone, part));
}

TEST_F(HoleCallouts, AConeHasItsAngle) {
    const auto sink = Drill(30, 30, {{"kind", kSink}, {"diameter", 6.0}, {"throughAll", 1.0}, {"headDiameter", 12.0}, {"headAngleDeg", 82.0}});
    const PartFeatures part(session);
    const auto cone = StepOfHole(sink, Feature::Shape::Cone, part);
    ASSERT_TRUE(cone);
    EXPECT_EQ(PossibleSizes({*cone}, part), std::vector<SizeKind>{SizeKind::Angle});
    Annotation item;
    item.on = {*cone};
    Size angle;
    angle.kind = SizeKind::Angle;
    item.content = angle;
    EXPECT_NEAR(Nominal(item, part).value_or(0.0), 82.0, 1e-6);
}

} // namespace
