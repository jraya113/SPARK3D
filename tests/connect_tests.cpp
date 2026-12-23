// Shapes that are suggested between faces.
#include "spark3d/connect/connect_faces.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

namespace {

using namespace spark3d;
using connect::ConnectSpec;
using connect::ConnectStyle;
using connect::FaceToConnect;
using kernel::KernelAdapter;
using kernel::Shape;
using kernel::Vec3;

FaceToConnect FaceLooking(const Shape& body, const Vec3& way) {
    for (const auto& face : KernelAdapter::EnumerateFaces(body)) {
        if (face.surfaceType == kernel::FaceSurfaceType::Plane && face.normal.x * way.x + face.normal.y * way.y + face.normal.z * way.z > 0.99) {
            return {body, face.index};
        }
    }
    return {body, -1};
}
FaceToConnect RoundFace(const Shape& body, bool largest) {
    FaceToConnect found{body, -1};
    double size = 0.0;
    for (const auto& face : KernelAdapter::EnumerateFaces(body)) {
        if (face.surfaceType == kernel::FaceSurfaceType::Cylinder && (found.face < 0 || (face.area > size) == largest)) {
            found.face = face.index;
            size = face.area;
        }
    }
    return found;
}
Shape Box(double x, double y, double z, const Vec3& at) { return KernelAdapter::MakeBox(x, y, z, at).value; }
double VolumeOf(const Shape& body) { return KernelAdapter::ComputeVolume(body).value; }

void Keep(const std::string& name, const std::vector<Shape>& shapes) {
    if (const char* folder = std::getenv("SPARK3D_KEEP_SHAPES")) {
        for (std::size_t i = 0; i < shapes.size(); ++i) {
            std::ofstream(std::string(folder) + "/" + name + "-" + std::to_string(i) + ".brep") << KernelAdapter::SerializeBrep(shapes[i]).value;
        }
    }
}

/// It touches all the faces, takes no space from the bodies and is in one piece. False when nothing was made,
/// which is a fault unless `mayFail`.
bool Check(const std::string& name, const std::vector<FaceToConnect>& faces, const std::vector<Shape>& avoid, const ConnectSpec& spec, bool mayFail = false) {
    SCOPED_TRACE(name + " " + std::to_string(static_cast<int>(spec.style)));
    const auto made = connect::ConnectFaces(faces, avoid, spec);
    if (!made) {
        EXPECT_GT(made.error.size(), 10U);
        EXPECT_TRUE(mayFail) << made.error;
        return false;
    }
    std::vector<Shape> kept{made.value};
    for (const auto& f : faces) {
        kept.push_back(f.body);
    }
    kept.insert(kept.end(), avoid.begin(), avoid.end());
    Keep(name + std::to_string(static_cast<int>(spec.style)), kept);
    EXPECT_TRUE(KernelAdapter::Validate(made.value).isValid);
    Shape all = made.value;
    const double sum = VolumeOf(made.value);
    EXPECT_GT(sum, 0.0);
    for (const auto& f : faces) {
        const auto overlap = KernelAdapter::Boolean(made.value, f.body, kernel::BooleanOp::Common);
        EXPECT_LT(overlap ? VolumeOf(overlap.value) : 0.0, 1.0e-3 * sum);
        const auto joined = KernelAdapter::Boolean(all, f.body, kernel::BooleanOp::Fuse);
        EXPECT_TRUE(joined) << joined.error;
        if (!joined) {
            return true;
        }
        all = joined.value;
    }
    EXPECT_EQ(KernelAdapter::Validate(all).solidCount, 1);
    for (const auto& body : avoid) {
        const auto overlap = KernelAdapter::Boolean(made.value, body, kernel::BooleanOp::Common);
        EXPECT_LT(overlap ? VolumeOf(overlap.value) : 0.0, 1.0e-3 * sum);
    }
    return true;
}

constexpr ConnectStyle kAll[] = {ConnectStyle::SmoothArms, ConnectStyle::FlatArms, ConnectStyle::Chain, ConnectStyle::Web, ConnectStyle::Block, ConnectStyle::Frame};

TEST(ConnectFacesTest, JoinsAWallAndABase) {
    const auto base = Box(40, 40, 10, {0, 0, 0}), wall = Box(10, 40, 40, {90, 0, 60});
    const std::vector<FaceToConnect> faces{FaceLooking(base, {0, 0, 1}), FaceLooking(wall, {-1, 0, 0})};
    for (const auto style : kAll) {
        Check("wall", faces, {}, {style, 0.5, 2.0});
    }
}

TEST(ConnectFacesTest, GoesAroundABody) {
    const auto left = Box(10, 30, 30, {0, 0, 0}), right = Box(10, 30, 30, {110, 0, 0});
    const auto post = KernelAdapter::MakeCylinder(12.0, 60.0, {{60, 15, -15}, {0, 0, 1}}).value;
    const std::vector<FaceToConnect> faces{FaceLooking(left, {1, 0, 0}), FaceLooking(right, {-1, 0, 0})};
    for (const auto style : {ConnectStyle::SmoothArms, ConnectStyle::FlatArms, ConnectStyle::Chain, ConnectStyle::Frame}) {
        Check("post", faces, {post}, {style, 0.3, 3.0});
    }
}

TEST(ConnectFacesTest, GoesOverABodyThatIsAsWideAsTheFaces) {
    const auto left = Box(5, 20, 20, {0, 0, 0}), right = Box(5, 20, 20, {65, 0, 0}), block = Box(8, 20, 14, {30, 0, 0});
    const std::vector<FaceToConnect> faces{FaceLooking(left, {1, 0, 0}), FaceLooking(right, {-1, 0, 0})};
    for (const auto style : {ConnectStyle::SmoothArms, ConnectStyle::FlatArms, ConnectStyle::Frame}) {
        Check("over", faces, {block}, {style, 0.5, 2.0});
    }
}

TEST(ConnectFacesTest, MeetsInTheMiddleOfThreeFaces) {
    std::vector<FaceToConnect> faces;
    for (int i = 0; i < 3; ++i) {
        const double angle = 2.0 * 3.14159265358979 * i / 3.0;
        const auto foot = KernelAdapter::MakeCylinder(10.0, 8.0, {{50 * std::cos(angle), 50 * std::sin(angle), 0}, {0, 0, 1}}).value;
        faces.push_back(FaceLooking(foot, {0, 0, 1}));
    }
    const auto top = KernelAdapter::MakeCylinder(15.0, 10.0, {{0, 0, 70}, {0, 0, 1}}).value;
    faces.push_back(FaceLooking(top, {0, 0, -1}));
    for (const auto style : {ConnectStyle::SmoothArms, ConnectStyle::FlatArms, ConnectStyle::Chain, ConnectStyle::Block, ConnectStyle::Frame}) {
        Check("stand", faces, {}, {style, 0.5, 2.0});
    }
}

TEST(ConnectFacesTest, LeavesTheBoreOfARoundPartOpen) {
    const auto ring = [](double x) {
        const kernel::Axis3 axis{{x, 0, 0}, {0, 0, 1}};
        return KernelAdapter::Boolean(KernelAdapter::MakeCylinder(15.0, 20.0, axis).value, KernelAdapter::MakeCylinder(10.0, 20.0, axis).value,
                                      kernel::BooleanOp::Cut)
            .value;
    };
    const auto left = ring(0.0), right = ring(90.0);
    const std::vector<FaceToConnect> faces{RoundFace(left, true), RoundFace(right, true)};
    for (const auto style : kAll) {
        Check("rings", faces, {}, {style, 0.5, 2.0});
        const auto made = connect::ConnectFaces(faces, {}, {style, 0.5, 2.0});
        const auto bore = KernelAdapter::MakeCylinder(9.0, 20.0, {{0, 0, 0}, {0, 0, 1}}).value;
        const auto inside = KernelAdapter::Boolean(made.value, bore, kernel::BooleanOp::Common);
        EXPECT_LT(inside ? VolumeOf(inside.value) : 0.0, 1.0e-6);
    }
    EXPECT_FALSE(connect::ConnectFaces({RoundFace(left, false), RoundFace(right, true)}, {}, {}));
}

TEST(ConnectFacesTest, MoreMaterialMakesItHeavier) {
    const auto base = Box(40, 40, 10, {0, 0, 0}), wall = Box(10, 40, 40, {90, 0, 60});
    const std::vector<FaceToConnect> faces{FaceLooking(base, {0, 0, 1}), FaceLooking(wall, {-1, 0, 0})};
    for (const auto style : {ConnectStyle::SmoothArms, ConnectStyle::FlatArms, ConnectStyle::Web, ConnectStyle::Frame}) {
        const auto light = connect::ConnectFaces(faces, {}, {style, 0.1, 2.0}), heavy = connect::ConnectFaces(faces, {}, {style, 0.9, 2.0});
        ASSERT_TRUE(light && heavy);
        EXPECT_GT(VolumeOf(heavy.value), 1.3 * VolumeOf(light.value));
    }
}

/// Numbers that are the same on every computer.
struct Dice {
    std::uint32_t state;
    double operator()(double from, double to) {
        state = state * 1664525U + 1013904223U;
        return from + (to - from) * static_cast<double>(state >> 8) / 16777216.0;
    }
    int operator()(int count) { return std::min(count - 1, static_cast<int>((*this)(0.0, static_cast<double>(count)))); }
};

Vec3 Plus(const Vec3& a, const Vec3& b, double times = 1.0) { return {a.x + b.x * times, a.y + b.y * times, a.z + b.z * times}; }
Vec3 CrossOf(const Vec3& a, const Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
Vec3 UnitOf(const Vec3& a) {
    const double length = std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z);
    return {a.x / length, a.y / length, a.z / length};
}

/// A body of a random kind and size at `at` with a face that looks about along `towards`: a plate with four
/// or six corners, the end of a round bar, or the outside of a round bar that lies across.
/// `isLevel` keeps it upright on the plane z = 0.
FaceToConnect RandomFace(Dice& dice, const Vec3& at, const Vec3& towards, bool isLevel) {
    const Vec3 tilted = UnitOf(Plus(towards, {dice(-0.3, 0.3), dice(-0.3, 0.3), isLevel ? 0.0 : dice(-0.3, 0.3)}));
    const Vec3 upright = CrossOf(tilted, CrossOf({0, 0, 1}, tilted));
    const Vec3 across = isLevel ? upright
                                : UnitOf(CrossOf(tilted, std::abs(tilted.z) < 0.8 ? Vec3{dice(-0.4, 0.4), dice(-0.4, 0.4), 1.0} : Vec3{1.0, dice(-0.4, 0.4), dice(-0.4, 0.4)}));
    const int kind = dice(4);
    if (kind == 2) {
        const double radius = dice(6.0, 14.0);
        return FaceLooking(KernelAdapter::MakeCylinder(radius, dice(5.0, 12.0), {at, {-tilted.x, -tilted.y, -tilted.z}}).value, tilted);
    }
    if (kind == 3) {
        const double radius = dice(7.0, 13.0), height = dice(12.0, 26.0);
        return RoundFace(KernelAdapter::MakeCylinder(radius, height, {Plus(at, across, -0.5 * height), across}).value, true);
    }
    std::vector<kernel::Vec2> corners;
    const double wide = dice(7.0, 20.0), high = dice(7.0, 20.0);
    if (kind == 0) {
        corners = {{-wide, -high}, {wide, -high}, {wide, high}, {-wide, high}};
    } else {
        for (int i = 0; i < 6; ++i) {
            corners.push_back({wide * std::cos(i * 1.0471975512), wide * std::sin(i * 1.0471975512)});
        }
    }
    const auto profile = KernelAdapter::MakePolygonFace(corners, {at, tilted, across}).value;
    return FaceLooking(KernelAdapter::Extrude(profile, {-tilted.x, -tilted.y, -tilted.z}, dice(4.0, 10.0)).value, tilted);
}

struct RandomCase {
    std::vector<FaceToConnect> faces;
    std::vector<Shape> avoid;
    ConnectSpec spec;
};

/// The next case of a row. The number decides how many faces there are and if a body is in the way.
RandomCase NextCase(Dice& dice, int number, ConnectStyle style) {
    RandomCase made;
    const int count = 2 + number % 4;
    const bool isLevel = number % 6 == 3; // A plate needs faces that lie in one plane.
    const double distant = dice(45.0, 80.0);
    std::vector<Vec3> places;
    std::vector<FaceToConnect>& faces = made.faces;
    while (static_cast<int>(places.size()) < count) {
        const Vec3 way = UnitOf({dice(-1.0, 1.0), dice(-1.0, 1.0), isLevel ? 0.0 : dice(-1.0, 1.0)});
        bool isApart = true;
        for (const auto& other : places) { // Wider than 70 degrees apart
            isApart = isApart && way.x * other.x + way.y * other.y + way.z * other.z < 0.3;
        }
        if (isApart || (count > 3 && places.size() > 2)) {
            places.push_back(way);
        }
    }
    for (const auto& way : places) {
        const double distance = distant * dice(0.8, 1.2);
        faces.push_back(RandomFace(dice, {way.x * distance, way.y * distance, way.z * distance}, {-way.x, -way.y, -way.z}, isLevel));
        EXPECT_GE(faces.back().face, 0);
    }
    if (number % 5 < 2) { // In the middle, where the arms would like to be
        const double size = distant * dice(0.15, 0.3);
        const Vec3 middle = count == 2 ? Vec3{0.5 * distant * (places[0].x + places[1].x), 0.5 * distant * (places[0].y + places[1].y), 0.5 * distant * (places[0].z + places[1].z)}
                                       : Vec3{dice(-4.0, 4.0), dice(-4.0, 4.0), isLevel ? 0.0 : dice(-4.0, 4.0)};
        made.avoid.push_back(number % 2 == 0 ? Box(size, size, size, Plus(middle, {size, size, size}, -0.5))
                                        : KernelAdapter::MakeCylinder(0.5 * size, 1.4 * size, {Plus(middle, {0, 0, 1}, -0.7 * size), {0, 0, 1}}).value);
    }
    made.spec = {style, dice(0.15, 0.85), dice(1.0, 3.0)};
    return made;
}

TEST(ConnectFacesTest, MakesSoundSolidsBetweenAllKindsOfFaces) {
    Dice dice{20261223U};
    int made = 0, tried = 0;
    for (int number = 0; number < 22; ++number) {
        const auto next = NextCase(dice, number, kAll[number % 6]);
        ++tried;
        made += Check("case" + std::to_string(number) + "_", next.faces, next.avoid, next.spec, true) ? 1 : 0;
    }
    // A case can be impossible, but that has to be rare.
    EXPECT_GE(made * 100, tried * 95) << made << " of " << tried;
}

// Rounding the corners of these two ran into a null pointer inside of Open CASCADE 8.0.1, each at another place.
TEST(ConnectFacesTest, SurvivesCornersThatOpenCascadeCannotRound) {
    Dice dice{3U};
    for (int number = 0; number <= 15; ++number) {
        const auto next = NextCase(dice, number, ConnectStyle::Chain);
        if (number == 7 || number == 15) {
            Check("corner" + std::to_string(number) + "_", next.faces, next.avoid, next.spec);
        }
    }
}

TEST(ConnectFacesTest, SaysWhenThereIsNoWay) {
    const auto left = Box(10, 30, 30, {0, 0, 0}), right = Box(10, 30, 30, {110, 0, 0});
    const std::vector<FaceToConnect> faces{FaceLooking(left, {1, 0, 0}), FaceLooking(right, {-1, 0, 0})};
    const auto cage = KernelAdapter::Boolean(Box(60, 90, 90, {80, -30, -30}), Box(50, 80, 80, {85, -25, -25}), kernel::BooleanOp::Cut);
    EXPECT_NE(connect::ConnectFaces(faces, {cage.value}, {}).error.find("no way"), std::string::npos);
    EXPECT_FALSE(connect::ConnectFaces({faces.front()}, {}, {}));
    const auto cap = Box(5, 60, 60, {11, -15, -15});
    EXPECT_NE(connect::ConnectFaces(faces, {cap}, {}).error.find("no room"), std::string::npos);
}

TEST(ConnectFacesTest, RefusesTooManyFacesAndEndlessDistances) {
    const auto first = FaceLooking(Box(10.0, 10.0, 10.0, {0, 0, 0}), {1, 0, 0});
    const auto second = FaceLooking(Box(10.0, 10.0, 10.0, {50, 0, 0}), {-1, 0, 0});
    std::vector<FaceToConnect> many(5000, first);
    many.push_back(second);
    EXPECT_NE(connect::ConnectFaces(many, {}, {}).error.find("at most"), std::string::npos);
    ConnectSpec spec;
    spec.clearance = 1.0e308;
    EXPECT_FALSE(connect::ConnectFaces({first, second}, {}, spec));
}

} // namespace
