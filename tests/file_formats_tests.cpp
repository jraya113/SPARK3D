#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/io/file_formats.hpp"
#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/measure.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <numbers>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

using spark3d::document::DocumentSession;
using spark3d::document::FeatureNode;
using spark3d::document::FeatureType;
using spark3d::io::AssemblyDocument;
using spark3d::io::MeshPart;
using spark3d::kernel::KernelAdapter;
using spark3d::kernel::Shape;
using spark3d::kernel::Triangles;
using spark3d::kernel::Vec3;
namespace io = spark3d::io;
namespace kernel = spark3d::kernel;

class FileFormatsTest : public ::testing::Test {
protected:
    void SetUp() override {
        const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
        folder = std::filesystem::temp_directory_path() / (std::string("spark3d_formats_") + info->name());
        std::filesystem::remove_all(folder);
        std::filesystem::create_directories(folder);
    }
    void TearDown() override {
        std::error_code ec;
        std::filesystem::remove_all(folder, ec);
    }

    std::filesystem::path Write(const std::string& name, const std::string& content) const {
        std::ofstream(folder / name, std::ios::binary) << content;
        return folder / name;
    }
    std::string Read(const std::string& name) const {
        std::ifstream in(folder / name, std::ios::binary);
        std::ostringstream out;
        out << in.rdbuf();
        return out.str();
    }

    std::filesystem::path folder;
};

/// A box as twelve triangles, or with its inside out.
Triangles BoxMesh(Vec3 low, Vec3 high, bool insideOut = false) {
    Triangles mesh;
    for (int i = 0; i < 8; ++i) {
        mesh.points.push_back({i & 1 ? high.x : low.x, i & 2 ? high.y : low.y, i & 4 ? high.z : low.z});
    }
    mesh.corners = {{0, 2, 3}, {0, 3, 1}, {4, 5, 7}, {4, 7, 6}, {0, 1, 5}, {0, 5, 4},
                    {2, 6, 7}, {2, 7, 3}, {0, 4, 6}, {0, 6, 2}, {1, 3, 7}, {1, 7, 5}};
    if (insideOut) {
        for (auto& t : mesh.corners) {
            std::swap(t[1], t[2]);
        }
    }
    return mesh;
}

Triangles Joined(const std::vector<Triangles>& parts) {
    Triangles all;
    for (const auto& part : parts) {
        const auto first = static_cast<std::uint32_t>(all.points.size());
        all.points.insert(all.points.end(), part.points.begin(), part.points.end());
        for (const auto& t : part.corners) {
            all.corners.push_back({t[0] + first, t[1] + first, t[2] + first});
        }
    }
    return all;
}

double VolumeOf(const Triangles& mesh) {
    double volume = 0.0;
    for (const auto& t : mesh.corners) {
        const Vec3& a = mesh.points[t[0]];
        const Vec3& b = mesh.points[t[1]];
        const Vec3& c = mesh.points[t[2]];
        volume += (a.x * (b.y * c.z - b.z * c.y) - a.y * (b.x * c.z - b.z * c.x) + a.z * (b.x * c.y - b.y * c.x)) / 6.0;
    }
    return volume;
}

Shape MeshBox(Vec3 low, Vec3 high) {
    auto shape = kernel::MakeMeshShape(BoxMesh(low, high));
    EXPECT_TRUE(shape.ok) << shape.error;
    return shape.value;
}

void ExpectBox(const Shape& shape, Vec3 low, Vec3 high, double tolerance = 1.0e-3) {
    const auto box = KernelAdapter::ComputeBoundingBox(shape);
    ASSERT_TRUE(box.ok) << box.error;
    EXPECT_NEAR(box.value.min.x, low.x, tolerance);
    EXPECT_NEAR(box.value.min.y, low.y, tolerance);
    EXPECT_NEAR(box.value.min.z, low.z, tolerance);
    EXPECT_NEAR(box.value.max.x, high.x, tolerance);
    EXPECT_NEAR(box.value.max.y, high.y, tolerance);
    EXPECT_NEAR(box.value.max.z, high.z, tolerance);
}

/// A plate with a hole beside a ball: flat, round and closed faces.
AssemblyDocument TwoBodies() {
    const auto plate = KernelAdapter::MakeBox(40.0, 30.0, 10.0);
    const auto pin = KernelAdapter::MakeCylinder(5.0, 30.0, {{20.0, 15.0, -10.0}, {0.0, 0.0, 1.0}});
    const auto cut = KernelAdapter::Boolean(plate.value, pin.value, kernel::BooleanOp::Cut);
    const auto ball = KernelAdapter::MakeSphere(6.0, {70.0, 0.0, 0.0});
    EXPECT_TRUE(cut.ok && ball.ok);
    AssemblyDocument doc;
    doc.name = "Two";
    doc.roots.push_back({"Plate", cut.value, {}, false, {}, {}});
    doc.roots.push_back({"Ball", ball.value, {}, false, {}, {}});
    return doc;
}

const double kPlateVolume = 40.0 * 30.0 * 10.0 - std::numbers::pi * 25.0 * 10.0;
const double kBallVolume = 4.0 / 3.0 * std::numbers::pi * 216.0;

/// Packs a model the way a 3MF file does, without compressing it.
std::string ThreeMf(const std::string& model) {
    struct Entry {
        std::string name;
        std::string data;
    };
    const std::vector<Entry> entries{
        {"[Content_Types].xml",
         R"(<?xml version="1.0"?><Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">)"
         R"(<Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/>)"
         R"(<Default Extension="model" ContentType="application/vnd.ms-package.3dmanufacturing-3dmodel+xml"/></Types>)"},
        {"_rels/.rels",
         R"(<?xml version="1.0"?><Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">)"
         R"(<Relationship Target="/3D/3dmodel.model" Id="rel0" )"
         R"(Type="http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel"/></Relationships>)"},
        {"3D/3dmodel.model", model},
    };
    std::string out;
    std::string directory;
    const auto number = [](std::string& to, std::size_t value, int bytes) {
        for (int i = 0; i < bytes; ++i) {
            to.push_back(static_cast<char>((value >> (8 * i)) & 0xFFU));
        }
    };
    for (const auto& [name, data] : entries) {
        std::uint32_t crc = 0xFFFFFFFFU;
        for (const char c : data) {
            crc ^= static_cast<unsigned char>(c);
            for (int bit = 0; bit < 8; ++bit) {
                crc = (crc >> 1U) ^ ((crc & 1U) != 0U ? 0xEDB88320U : 0U);
            }
        }
        std::string info; // Version, flags, method, date, checksum, sizes, lengths of name and extra
        number(info, 20, 2);
        number(info, 0, 4);
        number(info, 0x00210000U, 4);
        number(info, crc ^ 0xFFFFFFFFU, 4);
        number(info, data.size(), 4);
        number(info, data.size(), 4);
        number(info, name.size(), 2);
        number(info, 0, 2);
        number(directory, 0x02014B50U, 4);
        number(directory, 20, 2);
        directory += info;
        number(directory, 0, 6);
        number(directory, 0, 4);
        number(directory, out.size(), 4);
        directory += name;
        number(out, 0x04034B50U, 4);
        out += info + name + data;
    }
    const std::size_t start = out.size();
    out += directory;
    number(out, 0x06054B50U, 4);
    number(out, 0, 4);
    number(out, entries.size(), 2);
    number(out, entries.size(), 2);
    number(out, directory.size(), 4);
    number(out, start, 4);
    number(out, 0, 2);
    return out;
}

std::string MeshXml(const Triangles& mesh) {
    std::ostringstream out;
    out << "<mesh><vertices>";
    for (const auto& p : mesh.points) {
        out << "<vertex x=\"" << p.x << "\" y=\"" << p.y << "\" z=\"" << p.z << "\"/>";
    }
    out << "</vertices><triangles>";
    for (const auto& t : mesh.corners) {
        out << "<triangle v1=\"" << t[0] << "\" v2=\"" << t[1] << "\" v3=\"" << t[2] << "\"/>";
    }
    out << "</triangles></mesh>";
    return out.str();
}

FeatureNode Imported(const Shape& shape, const std::string& name) {
    const auto brep = KernelAdapter::SerializeBrep(shape);
    EXPECT_TRUE(brep.ok) << brep.error;
    FeatureNode f;
    f.type = FeatureType::ImportedBody;
    f.name = name;
    f.importedBrep = std::make_shared<const std::string>(brep.value);
    return f;
}

// --- Mesh bodies in the kernel ---

TEST(MeshShapeTest, IsMeasuredMovedAndScaled) {
    const auto mesh = MeshBox({0, 0, 0}, {10, 20, 30});
    EXPECT_TRUE(kernel::IsMesh(mesh));
    EXPECT_TRUE(KernelAdapter::Validate(mesh).isValid);
    EXPECT_NEAR(KernelAdapter::ComputeVolume(mesh).value, 6000.0, 1.0e-6);
    ExpectBox(mesh, {0, 0, 0}, {10, 20, 30});
    EXPECT_EQ(KernelAdapter::EnumerateFaces(mesh).size(), 1U);

    const auto text = KernelAdapter::SerializeBrep(mesh);
    ASSERT_TRUE(text.ok);
    const auto again = KernelAdapter::DeserializeBrep(text.value);
    ASSERT_TRUE(again.ok) << again.error;
    EXPECT_TRUE(kernel::IsMesh(again.value));

    const auto mirrored = KernelAdapter::MirrorShape(mesh, {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}});
    ASSERT_TRUE(mirrored.ok) << mirrored.error;
    ExpectBox(mirrored.value, {-10, 0, 0}, {0, 20, 30});
    EXPECT_NEAR(VolumeOf(kernel::TrianglesOf(mirrored.value)), 6000.0, 1.0e-6) << "turned inside out";

    const auto larger = kernel::ScaleShape(mesh, {0, 0, 0}, 2.0);
    ASSERT_TRUE(larger.ok) << larger.error;
    ExpectBox(larger.value, {0, 0, 0}, {20, 40, 60});
    EXPECT_NEAR(KernelAdapter::ComputeVolume(larger.value).value, 48000.0, 1.0e-6);
    const auto moved = kernel::TranslateShape(mesh, {5, 0, 0});
    ASSERT_TRUE(moved.ok) << moved.error;
    ExpectBox(moved.value, {5, 0, 0}, {15, 20, 30});
}

TEST(MeshShapeTest, SolidShapesAreNoMesh) {
    const auto box = KernelAdapter::MakeBox(1.0, 1.0, 1.0);
    EXPECT_FALSE(kernel::IsMesh(box.value));
    EXPECT_FALSE(kernel::IsMesh(Shape()));
    const auto both = kernel::MakeCompound({box.value, MeshBox({2, 0, 0}, {3, 1, 1})});
    ASSERT_TRUE(both.ok) << both.error;
    EXPECT_TRUE(kernel::IsMesh(both.value));
    const auto rest = kernel::WithoutMeshes(both.value);
    EXPECT_FALSE(kernel::IsMesh(rest));
    EXPECT_NEAR(KernelAdapter::ComputeVolume(rest).value, 1.0, 1.0e-9);
    EXPECT_TRUE(kernel::WithoutMeshes(MeshBox({0, 0, 0}, {1, 1, 1})).IsNull());
}

TEST(MeshShapeTest, FlatTrianglesBecomeWholeFaces) {
    const auto solid = kernel::SolidFromMesh(BoxMesh({0, 0, 0}, {10, 20, 30}));
    ASSERT_TRUE(solid.ok) << solid.error;
    const auto report = KernelAdapter::Validate(solid.value);
    EXPECT_TRUE(report.isValid);
    EXPECT_EQ(report.solidCount, 1);
    EXPECT_EQ(KernelAdapter::EnumerateFaces(solid.value).size(), 6U);
    EXPECT_NEAR(KernelAdapter::ComputeVolume(solid.value).value, 6000.0, 1.0e-6);

    const auto pin = KernelAdapter::MakeCylinder(2.0, 50.0, {{5.0, 10.0, -10.0}, {0.0, 0.0, 1.0}});
    const auto cut = KernelAdapter::Boolean(solid.value, pin.value, kernel::BooleanOp::Cut);
    ASSERT_TRUE(cut.ok) << cut.error;
    EXPECT_NEAR(KernelAdapter::ComputeVolume(cut.value).value, 6000.0 - std::numbers::pi * 4.0 * 30.0, 1.0e-3);
}

TEST(MeshShapeTest, SolidIsRepairedWhereTheMeaningIsClear) {
    const auto turned = kernel::SolidFromMesh(BoxMesh({0, 0, 0}, {10, 10, 10}, true));
    ASSERT_TRUE(turned.ok) << turned.error;
    EXPECT_NEAR(KernelAdapter::ComputeVolume(turned.value).value, 1000.0, 1.0e-6);

    const auto hollow = kernel::SolidFromMesh(
        Joined({BoxMesh({0, 0, 0}, {10, 10, 10}), BoxMesh({2, 2, 2}, {8, 8, 8}, true)}));
    ASSERT_TRUE(hollow.ok) << hollow.error;
    EXPECT_NEAR(KernelAdapter::ComputeVolume(hollow.value).value, 1000.0 - 216.0, 1.0e-6);

    // STL files list the corners of every triangle again.
    Triangles loose;
    const auto box = BoxMesh({0, 0, 0}, {10, 10, 10});
    for (const auto& t : box.corners) {
        const auto first = static_cast<std::uint32_t>(loose.points.size());
        for (const auto corner : t) {
            loose.points.push_back(box.points[corner]);
        }
        loose.corners.push_back({first, first + 1, first + 2});
    }
    const auto welded = kernel::SolidFromMesh(loose);
    ASSERT_TRUE(welded.ok) << welded.error;
    EXPECT_EQ(KernelAdapter::EnumerateFaces(welded.value).size(), 6U);
}

// Programs that cut meshes leave such triangles: the second corner of the first triangle lies on
// the longest side of the second one, which has no width.
TEST(MeshShapeTest, TriangleWithoutWidthDoesNotFoldItsFace) {
    Triangles mesh;
    mesh.points = {{32.309881, 27.536780, 11.694700}, {28.413379, 29.625880, 9.223501},
                   {28.413980, 29.625979, 9.222200},  {28.064281, 29.537080, 9.953201}, {31.0, 35.0, 5.0}};
    mesh.corners = {{0, 1, 3}, {1, 2, 3}, {1, 0, 4}, {2, 1, 4}, {3, 2, 4}, {0, 3, 4}};
    const auto solid = kernel::SolidFromMesh(mesh);
    ASSERT_TRUE(solid.ok) << solid.error;
    EXPECT_NEAR(KernelAdapter::ComputeVolume(solid.value).value, std::abs(VolumeOf(mesh)), 1.0e-3);
}

/// Cuts a smaller triangle out of the middle of a triangle.
void CutHole(Triangles& mesh, std::size_t triangle) {
    const auto [a, b, c] = mesh.corners[triangle];
    const auto first = static_cast<std::uint32_t>(mesh.points.size());
    const std::array<Vec3, 3> p{mesh.points[a], mesh.points[b], mesh.points[c]};
    for (std::size_t i = 0; i < 3; ++i) {
        const auto mix = [&](double Vec3::*axis) {
            return 0.4 * p[i].*axis + 0.3 * p[(i + 1) % 3].*axis + 0.3 * p[(i + 2) % 3].*axis;
        };
        mesh.points.push_back({mix(&Vec3::x), mix(&Vec3::y), mix(&Vec3::z)});
    }
    const std::uint32_t x = first;
    const std::uint32_t y = first + 1;
    const std::uint32_t z = first + 2;
    mesh.corners[triangle] = {a, b, y};
    mesh.corners.insert(mesh.corners.end(), {{a, y, x}, {b, c, z}, {b, z, y}, {c, a, x}, {c, x, z}});
}

TEST(MeshShapeTest, SmallGapsAreClosed) {
    auto mesh = BoxMesh({0, 0, 0}, {10, 20, 30});
    CutHole(mesh, 0);
    CutHole(mesh, 7);
    EXPECT_FALSE(kernel::SolidFromMesh(mesh).ok) << "only closes gaps when it can say so";
    kernel::ClosedGaps closed;
    const auto solid = kernel::SolidFromMesh(mesh, kernel::kMaxFacesOfMeshSolid, &closed);
    ASSERT_TRUE(solid.ok) << solid.error;
    EXPECT_EQ(closed.count, 2);
    EXPECT_GT(closed.largest, 1.0);
    EXPECT_LT(closed.largest, 5.0);
    EXPECT_EQ(KernelAdapter::EnumerateFaces(solid.value).size(), 6U) << "a flat gap becomes part of its face";
    EXPECT_NEAR(KernelAdapter::ComputeVolume(solid.value).value, 6000.0, 1.0e-6);

    ASSERT_TRUE(kernel::SolidFromMesh(BoxMesh({0, 0, 0}, {1, 1, 1}), 100, &closed).ok);
    EXPECT_EQ(closed.count, 0);
}

TEST(MeshShapeTest, GapsThatTouchAtACornerAreClosedOneByOne) {
    auto mesh = BoxMesh({0, 0, 0}, {10, 20, 30});
    CutHole(mesh, 0);
    const auto meets = mesh.corners[15];
    mesh.corners.erase(mesh.corners.begin() + 15);
    ASSERT_EQ(meets[2], 8U) << "the first corner of the hole";
    const auto both = Joined({mesh, BoxMesh({100, 0, 0}, {200, 100, 100})}); // Small compared to the whole mesh
    kernel::ClosedGaps closed;
    const auto solid = kernel::SolidFromMesh(both, kernel::kMaxFacesOfMeshSolid, &closed);
    ASSERT_TRUE(solid.ok) << solid.error;
    EXPECT_EQ(closed.count, 2);
    EXPECT_NEAR(KernelAdapter::ComputeVolume(solid.value).value, 1006000.0, 1.0e-3);
}

TEST(MeshShapeTest, SheetsAndLargeOpeningsAreNotClosed) {
    kernel::ClosedGaps closed;
    auto open = BoxMesh({0, 0, 0}, {10, 10, 10});
    open.corners.resize(10); // Without one side
    const auto box = kernel::SolidFromMesh(open, kernel::kMaxFacesOfMeshSolid, &closed);
    EXPECT_FALSE(box.ok);
    EXPECT_NE(box.error.find("gap"), std::string::npos) << box.error;

    // A small loose sheet beside a solid is small compared to the mesh, but it encloses nothing.
    Triangles sheet;
    sheet.points = {{50, 0, 0}, {51, 0, 0}, {51, 1, 0}, {50, 1, 0}};
    sheet.corners = {{0, 1, 2}, {0, 2, 3}};
    EXPECT_FALSE(kernel::SolidFromMesh(Joined({BoxMesh({0, 0, 0}, {10, 10, 10}), sheet}), 100, &closed).ok);
    EXPECT_EQ(closed.count, 0);
}

/// A ball of radius 10: a cube with `bands` x `bands` squares on each side, blown up.
Triangles BallMesh(int bands) {
    Triangles mesh;
    for (int side = 0; side < 6; ++side) {
        const auto place = [&](int i, int j) {
            const double u = 2.0 * i / bands - 1.0;
            const double v = 2.0 * j / bands - 1.0;
            const double w = side % 2 == 0 ? 1.0 : -1.0;
            const std::array<Vec3, 3> all{Vec3{w, u * w, v}, Vec3{v, w, u * w}, Vec3{u * w, v, w}};
            const Vec3 p = all[static_cast<std::size_t>(side / 2)];
            const double f = 10.0 / std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z);
            return Vec3{p.x * f, p.y * f, p.z * f};
        };
        for (int i = 0; i < bands; ++i) {
            for (int j = 0; j < bands; ++j) {
                const auto first = static_cast<std::uint32_t>(mesh.points.size());
                mesh.points.insert(mesh.points.end(), {place(i, j), place(i + 1, j), place(i + 1, j + 1), place(i, j + 1)});
                mesh.corners.push_back({first, first + 1, first + 2});
                mesh.corners.push_back({first, first + 2, first + 3});
            }
        }
    }
    return mesh;
}

TEST(MeshShapeTest, SimplifiedBallStaysClosedAndRound) {
    const Triangles ball = BallMesh(48);
    ASSERT_EQ(ball.corners.size(), 27648u);
    EXPECT_EQ(kernel::EstimateFaces(ball), 1u); // One round face, however fine the mesh is
    const Triangles simple = kernel::SimplifyMesh(ball, 1000);
    EXPECT_LE(simple.corners.size(), 1000u);
    EXPECT_GE(simple.corners.size(), 990u);
    for (const Vec3& p : simple.points) {
        EXPECT_NEAR(std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z), 10.0, 0.1);
    }
    const auto solid = kernel::SolidFromMesh(simple);
    ASSERT_TRUE(solid) << solid.error;
    EXPECT_TRUE(KernelAdapter::Validate(solid.value).isValid);
    const double volume = 4.0 / 3.0 * std::numbers::pi * 1000.0;
    EXPECT_NEAR(KernelAdapter::ComputeVolume(solid.value).value, volume, 0.01 * volume);
    // The same file gives the same result every time.
    EXPECT_EQ(kernel::SimplifyMesh(ball, 1000).corners, simple.corners);
}

TEST(MeshShapeTest, SimplifyingKeepsFlatFacesAndSharpEdges) {
    // A box with every triangle cut into four, three times over
    Triangles mesh = BoxMesh({0, 0, 0}, {10, 20, 30});
    for (int round = 0; round < 3; ++round) {
        Triangles finer;
        for (const auto& [i, j, k] : mesh.corners) {
            const auto middle = [&mesh](std::uint32_t a, std::uint32_t b) {
                const Vec3& p = mesh.points[a];
                const Vec3& q = mesh.points[b];
                return Vec3{(p.x + q.x) / 2, (p.y + q.y) / 2, (p.z + q.z) / 2};
            };
            const auto first = static_cast<std::uint32_t>(finer.points.size());
            finer.points.insert(finer.points.end(), {mesh.points[i], mesh.points[j], mesh.points[k], middle(i, j),
                                                     middle(j, k), middle(k, i)});
            finer.corners.push_back({first, first + 3, first + 5});
            finer.corners.push_back({first + 3, first + 1, first + 4});
            finer.corners.push_back({first + 5, first + 4, first + 2});
            finer.corners.push_back({first + 3, first + 4, first + 5});
        }
        mesh = std::move(finer);
    }
    ASSERT_EQ(mesh.corners.size(), 768u);
    EXPECT_EQ(kernel::EstimateFaces(mesh), 6u);
    for (const std::size_t target : {std::size_t{100}, std::size_t{12}}) {
        const auto solid = kernel::SolidFromMesh(kernel::SimplifyMesh(mesh, target));
        ASSERT_TRUE(solid) << solid.error;
        EXPECT_EQ(KernelAdapter::EnumerateFaces(solid.value).size(), 6u);
        EXPECT_NEAR(KernelAdapter::ComputeVolume(solid.value).value, 6000.0, 1.0e-6);
    }
}

TEST(MeshShapeTest, SimplifyingKeepsTheRimOfAnOpening) {
    // The half of the ball above z = 0. The bands of the cube have a line there.
    Triangles bowl = BallMesh(24);
    std::erase_if(bowl.corners, [&bowl](const auto& t) {
        return std::any_of(t.begin(), t.end(), [&bowl](std::uint32_t c) { return bowl.points[c].z < -1.0e-9; });
    });
    const Triangles simple = kernel::SimplifyMesh(bowl, 300);
    EXPECT_LE(simple.corners.size(), 300u);
    double lowest = 1.0;
    double widest = 0.0;
    for (const Vec3& p : simple.points) {
        lowest = std::min(lowest, p.z);
        widest = std::max(widest, std::hypot(p.x, p.y));
    }
    EXPECT_NEAR(lowest, 0.0, 0.05);
    EXPECT_NEAR(widest, 10.0, 0.1);
}

TEST(MeshShapeTest, SimplifyingStopsBeforeTheShapeIsLost) {
    const Triangles box = BoxMesh({0, 0, 0}, {10, 20, 30});
    EXPECT_EQ(kernel::SimplifyMesh(box, 100).corners.size(), 12u);
    EXPECT_EQ(kernel::SimplifyMesh(box, 0).corners.size(), 12u);
    EXPECT_TRUE(kernel::SimplifyMesh({}, 10).corners.empty());
    EXPECT_EQ(kernel::EstimateFaces({}), 0u);
}

TEST(MeshShapeTest, FaceWithACrossedOutlineGoesBackToTriangles) {
    // The top of a large part. One pair of triangles is flat within the accuracy of the file, but
    // Open CASCADE finds that the outline of the joined face crosses itself.
    Triangles mesh;
    mesh.points = {{9.797, 1542.355, -63.988},   {19.485, 1542.92, -64.043},  {19.032, 1541.945, -83.78},
                   {9.831, 1543.05, -44.304},    {19.621, 1543.625, -44.331}, {28.339, 1543.1975, -76.422},
                   {27.328, 1541.73, -100.327},  {29.21, 1544.255, -54.286},  {29.312, 1544.83, -34.476},
                   {38.27, 1543.985, -87.256},   {37.456, 1542.4113, -109.761}, {38.199, 1545.3575, -57.114}};
    const std::vector<std::array<std::uint32_t, 3>> top{{0, 1, 2}, {3, 4, 1},  {1, 0, 3},  {2, 5, 6},
                                                        {5, 2, 1}, {7, 1, 4},  {4, 8, 7},  {5, 9, 10},
                                                        {10, 6, 5}, {5, 11, 9}, {7, 11, 5}, {11, 7, 8}};
    // The sides stand on the outline and in the hole between corners 1, 5 and 7.
    const std::vector<std::array<std::uint32_t, 2>> rim{{0, 2}, {2, 6},  {6, 10}, {10, 9}, {9, 11}, {11, 8},
                                                        {8, 4}, {4, 3},  {3, 0},  {1, 5},  {5, 7},  {7, 1}};
    const auto count = static_cast<std::uint32_t>(mesh.points.size());
    for (std::uint32_t i = 0; i < count; ++i) {
        const Vec3 p = mesh.points[i];
        mesh.points.push_back({p.x, p.y - 2500.0, p.z});
    }
    for (const auto& [a, b, c] : top) {
        mesh.corners.push_back({a, b, c});
        mesh.corners.push_back({a + count, c + count, b + count});
    }
    for (const auto& [a, b] : rim) {
        mesh.corners.push_back({a, b, b + count});
        mesh.corners.push_back({a, b + count, a + count});
    }
    const auto solid = kernel::SolidFromMesh(mesh);
    ASSERT_TRUE(solid) << solid.error;
    EXPECT_TRUE(KernelAdapter::Validate(solid.value).isValid);
}

TEST(MeshShapeTest, RepeatedTrianglesAreLeftOut) {
    auto mesh = BoxMesh({0, 0, 0}, {10, 10, 10});
    mesh.corners.push_back({mesh.corners[3][1], mesh.corners[3][2], mesh.corners[3][0]});
    mesh.points.push_back({15, 5, 5});
    mesh.corners.push_back({1, 3, 8}); // A sheet without thickness, one triangle for each side
    mesh.corners.push_back({3, 1, 8});
    const auto solid = kernel::SolidFromMesh(mesh);
    ASSERT_TRUE(solid.ok) << solid.error;
    EXPECT_NEAR(KernelAdapter::ComputeVolume(solid.value).value, 1000.0, 1.0e-6);
}

TEST(MeshShapeTest, SaysWhyThereIsNoSolid) {
    auto open = BoxMesh({0, 0, 0}, {10, 10, 10});
    open.corners.pop_back();
    const auto gap = kernel::SolidFromMesh(open);
    EXPECT_FALSE(gap.ok);
    EXPECT_NE(gap.error.find("gap"), std::string::npos) << gap.error;

    EXPECT_FALSE(kernel::SolidFromMesh({}).ok);
    const auto many = kernel::SolidFromMesh(BoxMesh({0, 0, 0}, {10, 10, 10}), 5);
    EXPECT_FALSE(many.ok);
    EXPECT_NE(many.error.find("faces"), std::string::npos) << many.error;

    Triangles broken = BoxMesh({0, 0, 0}, {1, 1, 1});
    broken.corners[0][0] = 99;
    EXPECT_FALSE(kernel::MakeMeshShape(broken).ok);
    EXPECT_FALSE(kernel::SolidFromMesh(broken).ok);
}

// --- Files ---

TEST_F(FileFormatsTest, KnowsTheFormatByTheEnding) {
    EXPECT_EQ(io::FormatOf("a.STP")->kind, io::FileKind::Step);
    EXPECT_EQ(io::FormatOf("a.b.iges")->kind, io::FileKind::Iges);
    EXPECT_EQ(io::FormatOf("a.gltf")->kind, io::FileKind::Gltf);
    EXPECT_EQ(io::FormatOf("a.txt"), nullptr);
    EXPECT_EQ(io::FormatOf("step"), nullptr);
    EXPECT_FALSE(io::WriteModelFile(TwoBodies(), folder / "a.txt").ok);
    EXPECT_FALSE(io::WriteModelFile({}, folder / "a.step").ok);
}

TEST_F(FileFormatsTest, ExactFormatsKeepBothSolids) {
    for (const char* ending : {"step", "stp", "igs", "iges", "brep"}) {
        SCOPED_TRACE(ending);
        const auto path = folder / (std::string("two.") + ending);
        const auto written = io::WriteModelFile(TwoBodies(), path);
        ASSERT_TRUE(written.ok) << written.error;
        EXPECT_TRUE(written.value.empty());
        const auto read = io::ReadExactFile(path);
        ASSERT_TRUE(read.ok) << read.error;
        ASSERT_EQ(read.value.roots.size(), 2U);
        std::vector<double> volumes;
        for (const auto& part : read.value.roots) {
            const auto report = KernelAdapter::Validate(part.shape);
            EXPECT_TRUE(report.isValid) << part.name;
            EXPECT_EQ(report.solidCount, 1) << part.name;
            volumes.push_back(KernelAdapter::ComputeVolume(part.shape).value);
        }
        std::sort(volumes.begin(), volumes.end());
        EXPECT_NEAR(volumes[0], kBallVolume, 0.01);
        EXPECT_NEAR(volumes[1], kPlateVolume, 0.01);
    }
}

TEST_F(FileFormatsTest, MeshFormatsKeepBothBodiesClosed) {
    for (const char* ending : {"stl", "3mf", "obj", "ply", "glb"}) {
        SCOPED_TRACE(ending);
        const auto path = folder / (std::string("two.") + ending);
        const auto written = io::WriteModelFile(TwoBodies(), path);
        ASSERT_TRUE(written.ok) << written.error;
        const auto read = io::ReadMeshFile(path);
        ASSERT_TRUE(read.ok) << read.error;
        const bool namesBodies = ending != std::string_view("stl") && ending != std::string_view("ply");
        ASSERT_EQ(read.value.size(), namesBodies ? 2U : 1U);
        if (namesBodies) {
            EXPECT_EQ(read.value[0].name, "Plate");
            EXPECT_EQ(read.value[1].name, "Ball");
        }
        double volume = 0.0;
        for (const auto& part : read.value) {
            const auto solid = kernel::SolidFromMesh(part.mesh);
            ASSERT_TRUE(solid.ok) << part.name << ": " << solid.error;
            volume += KernelAdapter::ComputeVolume(solid.value).value;
        }
        EXPECT_NEAR(volume, kPlateVolume + kBallVolume, 0.01 * kPlateVolume);
        const auto shape = kernel::MakeMeshShape(read.value[0].mesh);
        ASSERT_TRUE(shape.ok);
        ExpectBox(shape.value, {0, namesBodies ? 0.0 : -6.0, namesBodies ? 0.0 : -6.0}, {namesBodies ? 40.0 : 76.0, 30, 10}, 0.05);
    }
}

TEST_F(FileFormatsTest, OnlyExactFormatsLeaveMeshesOut) {
    auto doc = TwoBodies();
    doc.roots.push_back({"Scan", MeshBox({0, 0, 50}, {10, 10, 60}), {}, false, {}, {}});
    for (const char* ending : {"step", "igs"}) {
        const auto path = folder / (std::string("all.") + ending);
        const auto written = io::WriteModelFile(doc, path);
        ASSERT_TRUE(written.ok) << written.error;
        EXPECT_EQ(written.value, std::vector<std::string>{"Scan"}) << ending;
        EXPECT_EQ(io::ReadExactFile(path).value.roots.size(), 2U) << ending;
    }
    for (const char* ending : {"stl", "3mf", "obj", "ply", "glb", "brep"}) {
        const auto written = io::WriteModelFile(doc, folder / (std::string("all.") + ending));
        ASSERT_TRUE(written.ok) << ending << ": " << written.error;
        EXPECT_TRUE(written.value.empty()) << ending;
    }
    const auto brep = io::ReadExactFile(folder / "all.brep");
    ASSERT_TRUE(brep.ok) << brep.error;
    ASSERT_EQ(brep.value.roots.size(), 3U);
    EXPECT_TRUE(kernel::IsMesh(brep.value.roots[2].shape));

    AssemblyDocument scan;
    scan.roots.push_back(doc.roots.back());
    const auto alone = io::WriteModelFile(scan, folder / "scan.step");
    EXPECT_FALSE(alone.ok);
    EXPECT_NE(alone.error.find("Convert it to a solid"), std::string::npos) << alone.error;
}

// Open CASCADE would put the name of the computer's user there.
TEST_F(FileFormatsTest, FilesDoNotNameTheUser) {
    ASSERT_TRUE(io::WriteModelFile(TwoBodies(), folder / "two.igs").ok);
    // The author and the organization come after the unit, the line width, the date, the
    // resolution and the largest coordinate.
    std::istringstream lines(Read("two.igs"));
    std::string header;
    for (std::string line; std::getline(lines, line);) {
        if (line.size() > 72 && line[72] == 'G') {
            header += line.substr(0, 72);
        }
    }
    std::vector<std::string> fields;
    for (std::size_t at = 0; at < header.size() && header[at] != ';';) {
        std::size_t digits = at;
        while (digits < header.size() && std::isdigit(static_cast<unsigned char>(header[digits]))) {
            ++digits;
        }
        std::size_t end = 0;
        if (digits > at && digits < header.size() && header[digits] == 'H') {
            end = digits + 1 + std::stoul(header.substr(at, digits - at)); // A text with its length in front
        } else {
            end = header.find_first_of(",;", at);
        }
        fields.push_back(header.substr(at, end - at));
        at = end + 1;
    }
    ASSERT_GT(fields.size(), 21U) << header;
    EXPECT_TRUE(fields[20].empty() || fields[20] == "0H") << fields[20];
    EXPECT_TRUE(fields[21].empty() || fields[21] == "0H") << fields[21];
}

TEST_F(FileFormatsTest, ThreeMfUsesUnitsPlacesAndComponents) {
    const std::string model =
        R"(<?xml version="1.0"?><model unit="inch" xmlns="http://schemas.microsoft.com/3dmanufacturing/core/2015/02">)"
        R"(<resources><object id="1" name="Cube" type="model">)" + MeshXml(BoxMesh({0, 0, 0}, {1, 1, 1})) +
        R"(</object><object id="2" name="Pair" type="model"><components><component objectid="1"/>)"
        R"(<component objectid="1" transform="1 0 0 0 1 0 0 0 1 3 0 0"/></components></object>)"
        R"(<object id="3" name="Unused" type="model">)" + MeshXml(BoxMesh({0, 0, 0}, {9, 9, 9})) +
        R"(</object></resources><build><item objectid="1" transform="2 0 0 0 1 0 0 0 1 0 0 10"/>)"
        R"(<item objectid="2"/></build></model>)";
    const auto read = io::ReadMeshFile(Write("placed.3mf", ThreeMf(model)));
    ASSERT_TRUE(read.ok) << read.error;
    ASSERT_GE(read.value.size(), 2U);
    const auto stretched = kernel::MakeMeshShape(read.value[0].mesh);
    ASSERT_TRUE(stretched.ok);
    ExpectBox(stretched.value, {0, 0, 254.0}, {50.8, 25.4, 279.4});
    double volume = 0.0;
    double right = 0.0;
    for (std::size_t i = 1; i < read.value.size(); ++i) {
        volume += VolumeOf(read.value[i].mesh);
        for (const auto& p : read.value[i].mesh.points) {
            right = std::max(right, p.x);
        }
    }
    EXPECT_NEAR(volume, 2.0 * 25.4 * 25.4 * 25.4, 1.0e-3);
    EXPECT_NEAR(right, 4.0 * 25.4, 1.0e-6);
}

TEST_F(FileFormatsTest, ThreeMfRefusesCirclesAndMissingObjects) {
    const auto model = [&](const std::string& objects) {
        return io::ReadMeshFile(Write("bad.3mf", ThreeMf(
            "<?xml version=\"1.0\"?><model unit=\"millimeter\" "
            "xmlns=\"http://schemas.microsoft.com/3dmanufacturing/core/2015/02\"><resources>" + objects +
            "</resources><build><item objectid=\"1\"/></build></model>")));
    };
    EXPECT_TRUE(model("<object id=\"1\">" + MeshXml(BoxMesh({0, 0, 0}, {1, 1, 1})) + "</object>").ok);
    EXPECT_FALSE(model("<object id=\"1\"><components><component objectid=\"1\"/></components></object>").ok);
    EXPECT_FALSE(model("<object id=\"1\"><components><component objectid=\"7\"/></components></object>").ok);
    EXPECT_FALSE(model("").ok);
    EXPECT_FALSE(io::ReadMeshFile(Write("text.3mf", "not an archive")).ok);
}

TEST_F(FileFormatsTest, GltfUsesNodesMetersAndFilesBesideIt) {
    std::string data;
    const auto box = BoxMesh({0, 0, 0}, {1, 2, 3});
    for (const auto& p : box.points) {
        for (const double value : {p.x, p.y, p.z}) {
            const auto number = static_cast<float>(value);
            std::array<char, 4> bytes{};
            std::memcpy(bytes.data(), &number, bytes.size());
            data.append(bytes.data(), bytes.size());
        }
    }
    for (const auto& t : box.corners) {
        for (const auto corner : t) {
            data.push_back(static_cast<char>(corner));
        }
    }
    Write("box.bin", data);
    const auto gltf = [](const std::string& uri) {
        return R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],)"
               R"("nodes":[{"scale":[0.01,0.01,0.01],"children":[1]},{"name":"Box","mesh":0,"translation":[5,0,0]}],)"
               R"("meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1}]}],)"
               R"("buffers":[{"uri":")" + uri + R"(","byteLength":132}],)"
               R"("bufferViews":[{"buffer":0,"byteLength":96},{"buffer":0,"byteOffset":96,"byteLength":36}],)"
               R"("accessors":[{"bufferView":0,"componentType":5126,"count":8,"type":"VEC3"},)"
               R"({"bufferView":1,"componentType":5121,"count":36,"type":"SCALAR"}]})";
    };
    const auto read = io::ReadMeshFile(Write("box.gltf", gltf("box.bin")));
    ASSERT_TRUE(read.ok) << read.error;
    ASSERT_EQ(read.value.size(), 1U);
    EXPECT_EQ(read.value[0].name, "Box");
    const auto shape = kernel::MakeMeshShape(read.value[0].mesh);
    ASSERT_TRUE(shape.ok);
    // The height of glTF is Y, and the depth points the other way.
    ExpectBox(shape.value, {50, -30, 0}, {60, 0, 20}, 1.0e-3);
    EXPECT_GT(VolumeOf(read.value[0].mesh), 0.0);

    std::filesystem::create_directories(folder / "sub");
    for (const char* uri : {"../box.bin", "https://example.com/box.bin", "/etc/hostname", "missing.bin", "..\\\\box.bin"}) {
        EXPECT_FALSE(io::ReadMeshFile(Write("sub/box.gltf", gltf(uri))).ok) << uri;
    }
}

TEST_F(FileFormatsTest, ObjObjectsBecomeParts) {
    const auto read = io::ReadMeshFile(Write("two.obj",
        "o First\nv 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\no Second\nv 0 0 5\nv 1 0 5\nv 1 1 5\nv 0 1 5\nf 4 5 6 7\n"));
    ASSERT_TRUE(read.ok) << read.error;
    ASSERT_EQ(read.value.size(), 2U);
    EXPECT_EQ(read.value[1].name, "Second");
    EXPECT_EQ(read.value[1].mesh.corners.size(), 2U);
    EXPECT_EQ(read.value[1].mesh.points.size(), 4U);
}

TEST_F(FileFormatsTest, StlRefusesWhatIsNoMesh) {
    EXPECT_FALSE(io::ReadMeshFile(folder / "missing.stl").ok);
    EXPECT_FALSE(io::ReadMeshFile(Write("empty.stl", "")).ok);
    EXPECT_FALSE(io::ReadMeshFile(Write("text.stl", "not a model")).ok);
    EXPECT_FALSE(io::ReadMeshFile(Write("none.stl", "solid none\nendsolid none\n")).ok);
}

// --- Mesh bodies in a document ---

TEST_F(FileFormatsTest, MeshBodyIsSavedMovedAndConverted) {
    DocumentSession session;
    const auto added = session.AddFeature(Imported(MeshBox({0, 0, 0}, {10, 10, 10}), "Scan"));
    ASSERT_TRUE(added.ok) << added.error;
    const std::string body = added.affectedBodyIds.at(0);

    FeatureNode scale;
    scale.type = FeatureType::ScaleBody;
    scale.targetBodyId = body;
    scale.parameters = {{"factor", 2.0}};
    const auto scaled = session.AddFeature(scale);
    ASSERT_TRUE(scaled.ok) << scaled.error;
    EXPECT_NEAR(session.GetBodyVolume(body).value, 8000.0, 1.0e-6);

    FeatureNode cut;
    cut.type = FeatureType::Shell;
    cut.targetBodyId = body;
    cut.targetFaceIds = {session.ListFaces(body).at(0).id};
    cut.parameters = {{"thickness", 1.0}};
    const auto refused = session.AddFeature(cut);
    EXPECT_FALSE(refused.ok);
    EXPECT_NE(refused.error.find("is a mesh"), std::string::npos) << refused.error;

    ASSERT_TRUE(spark3d::document::SaveDocument(session.ExportState(), folder / "scan.spark3d").ok);
    const auto loaded = spark3d::document::LoadDocument(folder / "scan.spark3d");
    ASSERT_TRUE(loaded.ok) << loaded.error;
    ASSERT_TRUE(session.LoadState(loaded.value).ok);
    EXPECT_NEAR(session.GetBodyVolume(body).value, 8000.0, 1.0e-6);

    // The conversion replaces the imported geometry, and the scale after it still counts.
    auto source = session.ListFeatures().at(0);
    source.importedBrep = Imported(kernel::SolidFromMesh(BoxMesh({0, 0, 0}, {10, 10, 10})).value, "Scan").importedBrep;
    const auto converted = session.UpdateFeature(source);
    ASSERT_TRUE(converted.ok) << converted.error;
    EXPECT_EQ(session.ListFaces(body).size(), 6U);
    EXPECT_NEAR(session.GetBodyVolume(body).value, 8000.0, 1.0e-6);
    cut.targetFaceIds = {session.ListFaces(body).at(0).id};
    const auto shelled = session.AddFeature(cut);
    EXPECT_TRUE(shelled.ok) << shelled.error;
    ASSERT_TRUE(session.Undo().ok);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(session.ListFaces(body).size(), 1U);
}

} // namespace
