// Lofts whose sections are joined at points that the user sets.
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/section_match.hpp"
#include "spark3d/kernel/solid_features.hpp"
#include "spark3d/kernel/solid_options.hpp"
#include "spark3d/kernel/surface_features.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <string>
#include <vector>

using namespace spark3d::kernel;

namespace {

Shape Must(const Result<Shape>& r) {
    EXPECT_TRUE(r) << r.error;
    return r.value;
}
Plane3 At(double z) {
    Plane3 plane;
    plane.origin = {0.0, 0.0, z};
    return plane;
}
ProfileCurve Line(Vec2 a, Vec2 b) {
    ProfileCurve c;
    c.points = {a, b};
    return c;
}
std::vector<ProfileCurve> Lines(const std::vector<Vec2>& corners, bool closed = true) {
    std::vector<ProfileCurve> all;
    for (std::size_t i = 0; i + (closed ? 0 : 1) < corners.size(); ++i) {
        all.push_back(Line(corners[i], corners[(i + 1) % corners.size()]));
    }
    return all;
}
Shape Face(const std::vector<Vec2>& corners, double z) {
    return Must(MakeProfileFaces(Lines(corners), At(z)));
}
const std::vector<Vec2> kSquare{{-10, -10}, {10, -10}, {10, 10}, {-10, 10}};
const std::vector<Vec2> kTurnedBack{{-10, -10}, {-10, 10}, {10, 10}, {10, -10}}; // Runs the other way

/// The place on the outline that lies on a point of the drawing.
double PlaceOf(const Shape& section, Vec3 at) {
    const auto points = PointsOfOutline(section);
    EXPECT_TRUE(points) << points.error;
    for (const auto& p : points.value) {
        if (std::hypot(p.at.x - at.x, p.at.y - at.y, p.at.z - at.z) < 1e-6) {
            return p.place;
        }
    }
    ADD_FAILURE() << "no point at " << at.x << ", " << at.y << ", " << at.z;
    return 0.0;
}
double Volume(const Shape& body) {
    const auto v = KernelAdapter::ComputeVolume(body);
    EXPECT_TRUE(v) << v.error;
    return v.value;
}
double Lofted(const std::vector<Shape>& sections, const std::vector<MatchedPlaces>& sets, bool ruled) {
    const auto matched = MatchSections(sections, sets);
    EXPECT_TRUE(matched) << matched.error;
    return matched ? Volume(Must(LoftSections(matched.value, ruled, {}, true))) : 0.0;
}

} // namespace

TEST(SectionMatchTest, JoinsTheCornersThatBelongTogether) {
    for (const auto& corners : {kSquare, kTurnedBack}) {
        const Shape low = Face(kSquare, 0);
        const Shape high = Face(corners, 30);
        const double from = PlaceOf(low, {-10, -10, 0});
        EXPECT_NEAR(Lofted({low, high}, {{from, PlaceOf(high, {-10, -10, 30})}}, true), 12000, 0.01);
        EXPECT_NEAR(Lofted({low, high}, {{from, PlaceOf(high, {-10, -10, 30})}}, false), 12000, 0.01);
        // Turned by one corner, the middle is a square with half of the area.
        EXPECT_NEAR(Lofted({low, high}, {{from, PlaceOf(high, {10, -10, 30})}}, true), 8000, 0.5);
        EXPECT_NEAR(Lofted({low, high}, {{from, PlaceOf(high, {-10, 10, 30})}}, true), 8000, 0.5);
    }
}

TEST(SectionMatchTest, JoinsSectionsWithOtherNumbersOfSides) {
    const Shape square = Face(kSquare, 0);
    const Shape triangle = Face({{-10, -10}, {10, -10}, {0, 10}}, 30);
    const std::vector<MatchedPlaces> sets{{PlaceOf(square, {-10, -10, 0}), PlaceOf(triangle, {-10, -10, 30})},
                                          {PlaceOf(square, {10, -10, 0}), PlaceOf(triangle, {10, -10, 30})}};
    const double volume = Lofted({square, triangle}, sets, true);
    EXPECT_GT(volume, 200 * 30);
    EXPECT_LT(volume, 400 * 30);

    ProfileCurve circle;
    circle.kind = SketchCurveKind::Circle;
    circle.points = {{0, 0}};
    circle.radius = 8;
    const Shape round = Must(MakeProfileFaces({circle}, At(30)));
    for (const double place : {0.0, 0.125, 0.4, 0.99}) {
        const double joined = Lofted({square, round}, {{PlaceOf(square, {10, 10, 0}), place}}, false);
        EXPECT_GT(joined, 0.4 * 200 * 30) << place;
        EXPECT_LT(joined, 400 * 30) << place;
        EXPECT_NEAR(Lofted({round, Must(MakeProfileFaces({circle}, At(50)))}, {{place, place}}, false), 64 * std::numbers::pi * 20, 1.0);
    }
}

TEST(SectionMatchTest, WorksWithTipsControlledEndsAndOpenLines) {
    const Shape low = Face(kSquare, 0);
    const Shape tip = Must(MakePointSection({0, 0, 30}));
    EXPECT_NEAR(Lofted({low, tip}, {{1.5, 0.0}}, true), 4000, 0.01);

    const Shape high = Face(kTurnedBack, 30);
    const auto matched = MatchSections({low, high}, {{PlaceOf(low, {10, 10, 0}), PlaceOf(high, {10, 10, 30})}});
    ASSERT_TRUE(matched) << matched.error;
    LoftSpec spec;
    spec.matched = true;
    spec.startWeight = 1.0;
    EXPECT_NEAR(Volume(Must(LoftSectionsWith(matched.value, spec))), 12000, 1.0);

    const Shape a = Must(MakeLines(Lines({{0, 0}, {10, 0}, {40, 0}}, false), At(0)));
    const Shape b = Must(MakeLines(Lines({{0, 0}, {30, 0}, {40, 0}}, false), At(20)));
    const auto open = MatchSections({a, b}, {{1.0, 1.0}});
    ASSERT_TRUE(open) << open.error;
    const auto surface = LoftLines(open.value, true, {}, true);
    ASSERT_TRUE(surface) << surface.error;
    EXPECT_FALSE(MatchSections({a, low}, {{0.0, 0.0}})) << "one is open and one is closed";
}

TEST(SectionMatchTest, RefusesSetsThatDoNotFit) {
    const Shape low = Face(kSquare, 0);
    const Shape high = Face(kSquare, 30);
    EXPECT_FALSE(MatchSections({low, high}, {}));
    EXPECT_FALSE(MatchSections({low, high}, {{1.0}}));
    EXPECT_FALSE(MatchSections({low, high}, {{1.0, std::numeric_limits<double>::quiet_NaN()}}));
    EXPECT_FALSE(MatchSections({low, high}, {{1.0, 1.0}, {1.0, 2.0}}));
    EXPECT_FALSE(MatchSections({low, high}, std::vector<MatchedPlaces>(1000, {1.0, 1.0})));
    EXPECT_FALSE(MatchSections({low, Shape{}}, {{1.0, 1.0}}));
    const auto crossed = MatchSections({low, high}, {{0.0, 0.0}, {1.0, 1.0}, {2.0, 3.0}, {3.0, 2.0}});
    EXPECT_NE(crossed.error.find("cross"), std::string::npos) << crossed.error;
    EXPECT_NEAR(Lofted({low, high}, {{-1.0, 1.0e6 + 3.0}}, true), 12000, 0.01) << "places go around";
    EXPECT_TRUE(MatchSections({low, high}, {{-1.0e300, 1.0e300}}));
}

TEST(SectionMatchTest, TellsWhereAPlaceLies) {
    const Shape low = Face(kSquare, 5);
    const auto points = PointsOfOutline(low);
    ASSERT_TRUE(points) << points.error;
    EXPECT_NEAR(points.value.back().place, 4.0, 1e-12);
    const auto middle = PointOnOutline(low, 0.5);
    ASSERT_TRUE(middle) << middle.error;
    EXPECT_NEAR(std::min(std::abs(middle.value.x), std::abs(middle.value.y)), 0.0, 1e-6);
    EXPECT_NEAR(middle.value.z, 5.0, 1e-9);
    EXPECT_FALSE(PointOnOutline(Shape{}, 0.0));
    const auto tip = PointsOfOutline(Must(MakePointSection({1, 2, 3})));
    ASSERT_TRUE(tip) << tip.error;
    ASSERT_EQ(tip.value.size(), 1U);
    EXPECT_NEAR(tip.value.front().at.y, 2.0, 1e-12);
}
