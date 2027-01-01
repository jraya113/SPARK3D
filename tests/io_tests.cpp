#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/io/slicer_project.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "mesh_parts.hpp"
#include "text_parsing.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <sstream>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

namespace {

using spark3d::io::AssemblyDocument;
using spark3d::io::AssemblyNode;
using spark3d::io::IoPipeline;
using spark3d::io::OrthoView;
using spark3d::io::StepSchema;
using spark3d::kernel::BoundingBox;
using spark3d::kernel::KernelAdapter;

constexpr double kBboxTol = 1.0e-2;
constexpr double kVolTol = 1.0e-1;

class TempDir {
public:
    explicit TempDir(const char* name)
        : path_(std::filesystem::temp_directory_path() / name) {
        std::filesystem::remove_all(path_);
        std::filesystem::create_directories(path_);
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
    }
    [[nodiscard]] std::filesystem::path File(const char* filename) const {
        return path_ / filename;
    }

private:
    std::filesystem::path path_;
};

std::string ReadAllText(const std::filesystem::path& p) {
    std::ifstream ifs(p, std::ios::binary);
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

void ExpectBoundsNear(const BoundingBox& a, const BoundingBox& b, double tol) {
    EXPECT_NEAR(a.min.x, b.min.x, tol);
    EXPECT_NEAR(a.min.y, b.min.y, tol);
    EXPECT_NEAR(a.min.z, b.min.z, tol);
    EXPECT_NEAR(a.max.x, b.max.x, tol);
    EXPECT_NEAR(a.max.y, b.max.y, tol);
    EXPECT_NEAR(a.max.z, b.max.z, tol);
}

TEST(IoTest, StepRoundTripPreservesBoundsVolumeAndAssemblyMetadata) {
    TempDir tmp("spark3d_io_step");

    const auto base = KernelAdapter::MakeBox(40.0, 20.0, 10.0, {0.0, 0.0, 0.0});
    const auto boss = KernelAdapter::MakeCylinder(5.0, 15.0, {{20.0, 10.0, 10.0}, {0.0, 0.0, 1.0}});
    ASSERT_TRUE(base.ok && boss.ok);

    const double expectedVol =
        KernelAdapter::ComputeVolume(base.value).value +
        KernelAdapter::ComputeVolume(boss.value).value;

    AssemblyDocument doc;
    doc.name = "TestAsm";
    AssemblyNode root;
    root.name = "RootAssembly";

    AssemblyNode n1;
    n1.name = "BasePlate";
    n1.shape = base.value;
    n1.hasColor = true;
    n1.color = {0.2, 0.5, 0.9, 1.0};
    n1.pmi.push_back({"Material", "AL-6061-T6"});

    AssemblyNode n2;
    n2.name = "BossPin";
    n2.shape = boss.value;
    n2.hasColor = true;
    n2.color = {0.9, 0.3, 0.2, 1.0};

    root.children.push_back(n1);
    root.children.push_back(n2);
    doc.roots.push_back(root);

    for (StepSchema schema : {StepSchema::AP203, StepSchema::AP214, StepSchema::AP242}) {
        const auto path = tmp.File(
            schema == StepSchema::AP203 ? "test_ap203.step"
            : schema == StepSchema::AP214 ? "test_ap214.step"
                                          : "test_ap242.step");
        ASSERT_TRUE(IoPipeline::ExportStep(doc, path, schema).ok);
        ASSERT_TRUE(std::filesystem::exists(path));

        const auto loaded = IoPipeline::ImportStep(path);
        ASSERT_TRUE(loaded.ok) << loaded.error;
        ASSERT_FALSE(loaded.value.roots.empty());

        double totalVol = 0.0;
        bool sawBasePlate = false;
        bool sawBossPin = false;
        bool sawColor = false;
        bool sawMaterialPmi = false;
        std::function<void(const AssemblyNode&)> accum = [&](const AssemblyNode& node) {
            if (node.name.find("BasePlate") != std::string::npos) sawBasePlate = true;
            if (node.name.find("BossPin") != std::string::npos) sawBossPin = true;
            if (node.hasColor) sawColor = true;
            for (const auto& p : node.pmi) {
                if (p.name == "Material" && p.text == "AL-6061-T6") {
                    sawMaterialPmi = true;
                }
            }
            if (!node.shape.IsNull()) {
                EXPECT_TRUE(KernelAdapter::Validate(node.shape).isValid);
                const auto v = KernelAdapter::ComputeVolume(node.shape);
                if (v) {
                    totalVol += v.value;
                }
            }
            for (const auto& c : node.children) {
                accum(c);
            }
        };
        for (const auto& r : loaded.value.roots) {
            accum(r);
        }
        EXPECT_NEAR(totalVol, expectedVol, kVolTol);
        EXPECT_TRUE(sawBasePlate);
        EXPECT_TRUE(sawBossPin);
        if (schema != StepSchema::AP203) {
            EXPECT_TRUE(sawColor);
            EXPECT_TRUE(sawMaterialPmi);
        }
    }

    // Single-part bounding-box & topology validity parity check
    AssemblyDocument singleDoc;
    AssemblyNode singleNode;
    singleNode.name = "SingleBox";
    singleNode.shape = base.value;
    singleDoc.roots.push_back(singleNode);
    const auto singlePath = tmp.File("single.step");
    ASSERT_TRUE(IoPipeline::ExportStep(singleDoc, singlePath, StepSchema::AP242).ok);
    const auto singleLoaded = IoPipeline::ImportStep(singlePath);
    ASSERT_TRUE(singleLoaded.ok);
    ASSERT_EQ(singleLoaded.value.roots.size(), 1U);
    EXPECT_TRUE(KernelAdapter::Validate(singleLoaded.value.roots[0].shape).isValid);
    const auto origBb = KernelAdapter::ComputeBoundingBox(base.value).value;
    const auto loadedBb = KernelAdapter::ComputeBoundingBox(singleLoaded.value.roots[0].shape).value;
    ExpectBoundsNear(origBb, loadedBb, kBboxTol);
}

TEST(IoTest, SeveralThreadsWriteAndReadStepFiles) {
    TempDir tmp("spark3d_io_step_threads");
    constexpr std::size_t kThreads = 4;
    std::array<std::string, kThreads> problems;
    std::vector<std::thread> threads;
    for (std::size_t i = 0; i < kThreads; ++i) {
        threads.emplace_back([&tmp, &problem = problems[i], i]() {
            const double height = 10.0 + static_cast<double>(i);
            const auto file = tmp.File(("part" + std::to_string(i) + ".step").c_str());
            for (int round = 0; round < 5 && problem.empty(); ++round) {
                AssemblyDocument doc;
                AssemblyNode node;
                node.name = "Box";
                node.shape = KernelAdapter::MakeBox(20.0, 30.0, height).value;
                doc.roots.push_back(node);
                const auto written = IoPipeline::ExportStep(doc, file, i % 2 == 0 ? StepSchema::AP242 : StepSchema::AP214);
                const auto read = IoPipeline::ImportStep(file);
                if (!written.ok || !read.ok || read.value.roots.size() != 1U) {
                    problem = "failed: " + written.error + read.error;
                } else if (std::abs(KernelAdapter::ComputeBoundingBox(read.value.roots[0].shape).value.max.z - height) > kBboxTol) {
                    problem = "the file has the part of another thread";
                }
            }
        });
    }
    for (auto& thread : threads) {
        thread.join();
    }
    for (const auto& problem : problems) {
        EXPECT_EQ(problem, "");
    }
}

TEST(IoTest, BrepAndIgesRoundTrip) {
    TempDir tmp("spark3d_io_brep_iges");
    const auto box = KernelAdapter::MakeBox(15.0, 25.0, 35.0);
    ASSERT_TRUE(box.ok);
    const auto origBb = KernelAdapter::ComputeBoundingBox(box.value).value;
    const double expectedSurfaceArea = 2.0 * (15.0 * 25.0 + 25.0 * 35.0 + 15.0 * 35.0);

    const auto brepPath = tmp.File("part.brep");
    ASSERT_TRUE(IoPipeline::ExportBrep(box.value, brepPath).ok);
    const auto brepLoaded = IoPipeline::ImportBrep(brepPath);
    ASSERT_TRUE(brepLoaded.ok) << brepLoaded.error;
    EXPECT_TRUE(KernelAdapter::Validate(brepLoaded.value).isValid);
    EXPECT_NEAR(KernelAdapter::ComputeVolume(brepLoaded.value).value, 13125.0, kVolTol);
    ExpectBoundsNear(origBb, KernelAdapter::ComputeBoundingBox(brepLoaded.value).value, kBboxTol);

    AssemblyDocument doc;
    doc.roots.push_back({"Box", box.value, {}, false, {}, {}});
    const auto igesPath = tmp.File("part.igs");
    ASSERT_TRUE(IoPipeline::ExportIges(doc, igesPath).ok);
    const auto igesLoaded = IoPipeline::ImportIges(igesPath);
    ASSERT_TRUE(igesLoaded.ok) << igesLoaded.error;
    ASSERT_FALSE(igesLoaded.value.roots.empty());
    double igesArea = 0.0;
    BoundingBox igesBb{};
    bool hasIgesBb = false;
    std::function<void(const AssemblyNode&)> checkIges = [&](const AssemblyNode& node) {
        if (!node.shape.IsNull()) {
            const auto area = KernelAdapter::ComputeSurfaceArea(node.shape);
            if (area) igesArea += area.value;
            const auto bb = KernelAdapter::ComputeBoundingBox(node.shape);
            if (bb) {
                if (!hasIgesBb) {
                    igesBb = bb.value;
                    hasIgesBb = true;
                } else {
                    igesBb.min.x = std::min(igesBb.min.x, bb.value.min.x);
                    igesBb.min.y = std::min(igesBb.min.y, bb.value.min.y);
                    igesBb.min.z = std::min(igesBb.min.z, bb.value.min.z);
                    igesBb.max.x = std::max(igesBb.max.x, bb.value.max.x);
                    igesBb.max.y = std::max(igesBb.max.y, bb.value.max.y);
                    igesBb.max.z = std::max(igesBb.max.z, bb.value.max.z);
                }
            }
        }
        for (const auto& c : node.children) checkIges(c);
    };
    for (const auto& r : igesLoaded.value.roots) checkIges(r);
    ASSERT_TRUE(hasIgesBb);
    ExpectBoundsNear(origBb, igesBb, kBboxTol);
    EXPECT_NEAR(igesArea, expectedSurfaceArea, kVolTol);
}

TEST(IoTest, ThreeMfRoundTripPreservesBoundsAndVolume) {
    TempDir tmp("spark3d_io_3mf");
    const auto box = KernelAdapter::MakeBox(30.0, 20.0, 10.0, {1.0, 2.0, 3.0});
    ASSERT_TRUE(box.ok);
    const auto origBb = KernelAdapter::ComputeBoundingBox(box.value).value;
    const double origVol = KernelAdapter::ComputeVolume(box.value).value;

    AssemblyDocument doc;
    doc.name = "Box3mf";
    doc.roots.push_back({"Box", box.value, {}, false, {}, {}});

    const auto path = tmp.File("box.3mf");
    const auto expRes = IoPipeline::Export3mf(doc, path);
    ASSERT_TRUE(expRes.ok) << expRes.error;
    ASSERT_TRUE(std::filesystem::exists(path));

    const auto impRes = IoPipeline::Import3mf(path);
    ASSERT_TRUE(impRes.ok) << impRes.error;
    ExpectBoundsNear(origBb, IoPipeline::ComputeMeshBounds(impRes.value), kBboxTol);
    EXPECT_NEAR(IoPipeline::ComputeMeshVolume(impRes.value), origVol, 1.0);
}

TEST(IoTest, GltfGlbRoundTripPreservesBoundsAndVolume) {
    TempDir tmp("spark3d_io_gltf");
    const auto box = KernelAdapter::MakeBox(25.0, 15.0, 12.0, {-5.0, 0.0, 2.0});
    ASSERT_TRUE(box.ok);
    const auto origBb = KernelAdapter::ComputeBoundingBox(box.value).value;
    const double origVol = KernelAdapter::ComputeVolume(box.value).value;

    AssemblyDocument doc;
    doc.name = "BoxGlb";
    doc.roots.push_back({"Box", box.value, {}, false, {}, {}});

    const auto path = tmp.File("box.glb");
    const auto expRes = IoPipeline::ExportGltf(doc, path);
    ASSERT_TRUE(expRes.ok) << expRes.error;
    ASSERT_TRUE(std::filesystem::exists(path));

    const auto impRes = IoPipeline::ImportGltf(path);
    ASSERT_TRUE(impRes.ok) << impRes.error;
    ExpectBoundsNear(origBb, IoPipeline::ComputeMeshBounds(impRes.value), kBboxTol);
    EXPECT_NEAR(IoPipeline::ComputeMeshVolume(impRes.value), origVol, 1.0);
}

TEST(IoTest, StlObjPlyRoundTrip) {
    TempDir tmp("spark3d_io_meshes");
    const auto box = KernelAdapter::MakeBox(10.0, 10.0, 10.0);
    ASSERT_TRUE(box.ok);
    const auto origBb = KernelAdapter::ComputeBoundingBox(box.value).value;

    AssemblyDocument doc;
    doc.roots.push_back({"Box", box.value, {}, false, {}, {}});

    const auto stlPath = tmp.File("box.stl");
    ASSERT_TRUE(IoPipeline::ExportStl(box.value, stlPath, true).ok);
    const auto stlLoaded = IoPipeline::ImportStl(stlPath);
    ASSERT_TRUE(stlLoaded.ok) << stlLoaded.error;
    const auto stlBb = KernelAdapter::ComputeBoundingBox(stlLoaded.value);
    ASSERT_TRUE(stlBb.ok) << stlBb.error;
    ExpectBoundsNear(origBb, stlBb.value, kBboxTol);
    const auto stlMesh = IoPipeline::TessellateShape(stlLoaded.value);
    ASSERT_TRUE(stlMesh.ok) << stlMesh.error;
    EXPECT_NEAR(IoPipeline::ComputeMeshVolume(stlMesh.value), 1000.0, kVolTol);

    const auto objPath = tmp.File("box.obj");
    ASSERT_TRUE(IoPipeline::ExportObj(doc, objPath).ok);
    const auto objLoaded = IoPipeline::ImportObj(objPath);
    ASSERT_TRUE(objLoaded.ok) << objLoaded.error;
    ExpectBoundsNear(origBb, IoPipeline::ComputeMeshBounds(objLoaded.value), kBboxTol);
    EXPECT_NEAR(IoPipeline::ComputeMeshVolume(objLoaded.value), 1000.0, kVolTol);

    const auto plyPath = tmp.File("box.ply");
    ASSERT_TRUE(IoPipeline::ExportPly(doc, plyPath).ok);
    const auto plyLoaded = IoPipeline::ImportPly(plyPath);
    ASSERT_TRUE(plyLoaded.ok) << plyLoaded.error;
    ExpectBoundsNear(origBb, IoPipeline::ComputeMeshBounds(plyLoaded.value), kBboxTol);
    EXPECT_NEAR(IoPipeline::ComputeMeshVolume(plyLoaded.value), 1000.0, kVolTol);
}

TEST(IoTest, StlExportWritesBothFormats) {
    TempDir tmp("spark3d_io_stl");
    const auto box = KernelAdapter::MakeBox(10.0, 20.0, 30.0);
    ASSERT_TRUE(box.ok);
    const auto origBb = KernelAdapter::ComputeBoundingBox(box.value).value;
    for (const bool binary : {true, false}) {
        SCOPED_TRACE(binary ? "binary" : "ASCII");
        const auto path = tmp.File(binary ? "binary.stl" : "ascii.stl");
        ASSERT_TRUE(IoPipeline::ExportStl(box.value, path, binary).ok);
        const auto loaded = IoPipeline::ImportStl(path);
        ASSERT_TRUE(loaded.ok) << loaded.error;
        ExpectBoundsNear(origBb, KernelAdapter::ComputeBoundingBox(loaded.value).value, kBboxTol);
        const auto mesh = IoPipeline::TessellateShape(loaded.value);
        ASSERT_TRUE(mesh.ok) << mesh.error;
        // A positive volume also shows that the facets face outwards.
        EXPECT_NEAR(IoPipeline::ComputeMeshVolume(mesh.value), 6000.0, kVolTol);
    }
    // 80-byte header, triangle count, then 50 bytes for each of the 12 triangles.
    EXPECT_EQ(std::filesystem::file_size(tmp.File("binary.stl")), 84U + 12U * 50U);

    // A file that is written in several pieces.
    const auto ball = KernelAdapter::MakeSphere(20.0);
    ASSERT_TRUE(ball.ok);
    const auto path = tmp.File("ball.stl");
    ASSERT_TRUE(IoPipeline::ExportStl(ball.value, path, true, 0.005).ok);
    const auto mesh = IoPipeline::TessellateShape(ball.value, 0.005);
    ASSERT_TRUE(mesh.ok);
    ASSERT_GT(mesh.value.triangles.size(), 11000U);
    std::array<unsigned char, 84> start{};
    std::ifstream(path, std::ios::binary).read(reinterpret_cast<char*>(start.data()), start.size());
    const std::size_t count = start[80] + start[81] * 256U + start[82] * 65536U;
    EXPECT_GT(count, 11000U);
    EXPECT_EQ(std::filesystem::file_size(path), 84U + count * 50U);
    const auto loaded = IoPipeline::ImportStl(path);
    ASSERT_TRUE(loaded.ok) << loaded.error;
    const auto again = IoPipeline::TessellateShape(loaded.value);
    ASSERT_TRUE(again.ok);
    EXPECT_NEAR(IoPipeline::ComputeMeshVolume(again.value), IoPipeline::ComputeMeshVolume(mesh.value), 0.1);
}

TEST(IoTest, StlExportReportsUnwritableFile) {
    TempDir tmp("spark3d_io_stl_unwritable");
    const auto box = KernelAdapter::MakeBox(1.0, 1.0, 1.0);
    ASSERT_TRUE(box.ok);
    const auto folder = tmp.File("folder.stl");
    std::filesystem::create_directories(folder);
    EXPECT_FALSE(IoPipeline::ExportStl(box.value, folder).ok);
}

std::filesystem::path WriteFile(const std::filesystem::path& path, const std::string& content) {
    std::ofstream(path, std::ios::binary) << content;
    return path;
}

TEST(IoTest, ObjAndPlyImportersRejectMalformedInput) {
    TempDir tmp("spark3d_io_bad_meshes");
    const std::string tri = "v 0 0 0\nv 1 0 0\nv 0 1 0\n";

    const auto obj = [&](const std::string& text) {
        return IoPipeline::ImportObj(WriteFile(tmp.File("in.obj"), text));
    };
    ASSERT_TRUE(obj(tri + "f 1 2 3\n").ok);
    EXPECT_TRUE(obj(tri + "f 1/1/1 2//2 3 # comment\n").ok);
    EXPECT_TRUE(obj("f 1 2 3\n" + tri).ok) << "faces may come before their vertices";
    const auto relative = obj(tri + "f -3 -2 -1\n");
    ASSERT_TRUE(relative.ok) << relative.error;
    EXPECT_EQ(relative.value.triangles[0], (std::array<std::uint32_t, 3>{0, 1, 2}));
    for (const char* bad : {
             "f a b c\n", "f 1 2 99999999999999999999\n", "f 1 2 4\n", "f 0 1 2\n", "f -4 1 2\n",
             "f 1 2\n", "f / / /\n", "v 1 nope 2\nf 1 2 3\n", "v 1 nan 2\nf 1 2 3\n", "v 1e999 0 0\nf 1 2 3\n"}) {
        const auto res = obj(tri + bad);
        EXPECT_FALSE(res.ok) << bad;
        EXPECT_FALSE(res.error.empty()) << bad;
    }

    const auto ply = [&](const std::string& vertices, const std::string& faces, const std::string& body) {
        return IoPipeline::ImportPly(WriteFile(
            tmp.File("in.ply"),
            "ply\nformat ascii 1.0\nelement vertex " + vertices + "\nproperty float x\nproperty float y\nproperty float z\nelement face " +
                faces + "\nproperty list uchar int vertex_indices\nend_header\n" + body));
    };
    const std::string plyTri = "0 0 0\n1 0 0\n0 1 0\n";
    ASSERT_TRUE(ply("3", "1", plyTri + "3 0 1 2\n").ok);
    EXPECT_FALSE(ply("99999999999999999", "1", plyTri + "3 0 1 2\n").ok);
    EXPECT_FALSE(ply("-1", "1", plyTri + "3 0 1 2\n").ok);
    EXPECT_FALSE(ply("3", "1", plyTri + "99999999999999999 0 1 2\n").ok);
    EXPECT_FALSE(ply("3", "1", plyTri + "3 0 1 3\n").ok);
    EXPECT_FALSE(ply("3", "1", plyTri + "3 0 1 -1\n").ok);
    EXPECT_FALSE(ply("3", "2", plyTri + "3 0 1 2\n").ok);
    EXPECT_FALSE(IoPipeline::ImportPly(WriteFile(
        tmp.File("binary.ply"), "ply\nformat binary_little_endian 1.0\nend_header\n")).ok);
}

void AppendU32(std::string& out, std::uint32_t v) {
    for (int shift = 0; shift < 32; shift += 8) {
        out.push_back(static_cast<char>((v >> shift) & 0xFFU));
    }
}

/// Builds a GLB from its JSON text and binary chunk.
std::string MakeGlb(std::string json, std::string bin) {
    json.resize((json.size() + 3) / 4 * 4, ' ');
    bin.resize((bin.size() + 3) / 4 * 4, '\0');
    std::string out = "glTF";
    AppendU32(out, 2);
    AppendU32(out, static_cast<std::uint32_t>(12 + 8 + json.size() + 8 + bin.size()));
    AppendU32(out, static_cast<std::uint32_t>(json.size()));
    out += "JSON" + json;
    AppendU32(out, static_cast<std::uint32_t>(bin.size()));
    out += std::string("BIN\0", 4) + bin;
    return out;
}

TEST(IoTest, GltfImporterChecksEveryRange) {
    TempDir tmp("spark3d_io_bad_glb");

    // One triangle: three uint32 indices at byte 0, then three float positions at byte 12.
    std::string bin;
    for (const std::uint32_t i : {0U, 1U, 2U}) AppendU32(bin, i);
    for (const std::uint32_t f : {0U, 0U, 0U, 0x3F800000U, 0U, 0U, 0U, 0x3F800000U, 0U}) AppendU32(bin, f);
    const std::string good =
        R"({"meshes":[{"primitives":[{"attributes":{"POSITION":1},"indices":0}]}],)"
        R"("bufferViews":[{"buffer":0,"byteLength":12},{"buffer":0,"byteOffset":12,"byteLength":36}],)"
        R"("accessors":[{"bufferView":0,"componentType":5125,"count":3,"type":"SCALAR"},)"
        R"({"bufferView":1,"componentType":5126,"count":3,"type":"VEC3"}]})";
    const auto import = [&](const std::string& json, const std::string& data) {
        return IoPipeline::ImportGltf(WriteFile(tmp.File("in.glb"), MakeGlb(json, data)));
    };
    const auto ok = import(good, bin);
    ASSERT_TRUE(ok.ok) << ok.error;
    ASSERT_EQ(ok.value.triangles.size(), 1U);
    EXPECT_EQ(ok.value.positions[1][0], 1000.0F) << "glTF counts in meters";

    struct Edit {
        const char* from;
        const char* to;
    };
    for (const Edit& e : std::vector<Edit>{
             {R"(5125,"count":3)", R"(5125,"count":3000000)"},
             {R"(5125,"count":3)", R"(5125,"count":4611686018427387907)"}, // count * 4 overflows to 12
             {R"(5126,"count":3)", R"(5126,"count":1537228672809129302)"}, // count * 12 overflows
             {R"(5125,"count":3)", R"(5125,"count":-3)"},
             {R"(5125,"count":3)", R"(5125,"count":1e30)"},
             {R"(5125,"count":3)", R"(5125,"count":"3")"},
             {R"(5125,"count":3)", R"(5125,"count":2)"},
             {R"("byteOffset":12)", R"("byteOffset":18446744073709551604)"},
             {R"("byteOffset":12)", R"("byteStride":4,"byteOffset":12)"},
             {R"("indices":0)", R"("indices":-1)"},
             {R"("indices":0)", R"("indices":7)"},
             {R"("indices":0)", R"("mode":1,"indices":0)"},
             {R"("bufferView":1)", R"("bufferView":9)"},
             {R"("POSITION":1)", R"("NORMAL":1)"},
             {R"("meshes")", R"("nothing")"},
             {"5126", "5123"},
             {"5125", "5126"}}) {
        std::string json = good;
        const auto at = json.find(e.from);
        ASSERT_NE(at, std::string::npos) << e.from;
        json.replace(at, std::string(e.from).size(), e.to);
        const auto res = import(json, bin);
        EXPECT_FALSE(res.ok) << e.from << " -> " << e.to;
        EXPECT_FALSE(res.error.empty());
    }

    std::string outOfRange = bin;
    outOfRange[8] = 3; // the third index now points past the last vertex
    EXPECT_FALSE(import(good, outOfRange).ok);
    EXPECT_FALSE(import("[]", bin).ok);
    EXPECT_FALSE(import("null", bin).ok);

    const std::string whole = MakeGlb(good, bin);
    for (std::size_t len = 0; len < whole.size(); len += 7) {
        EXPECT_FALSE(IoPipeline::ImportGltf(WriteFile(tmp.File("cut.glb"), whole.substr(0, len))).ok) << len;
    }
}

TEST(IoTest, SvgAndDxfImportersRejectMalformedInput) {
    TempDir tmp("spark3d_io_bad_drawings");
    const auto svg = [&](const std::string& body) {
        return IoPipeline::ImportSvg(WriteFile(tmp.File("in.svg"), "<svg>" + body + "</svg>"));
    };
    const auto good = svg("<!-- <line x1='bad'/> --><line y2='4' x2=\"3mm\" x1='+1' y1='2.5e0'/>"
                          "<polyline points=\"0,0 1,1\n2 , 2\"/><linearGradient id='g'/>");
    ASSERT_TRUE(good.ok) << good.error;
    ASSERT_EQ(good.value.segments.size(), 1U);
    EXPECT_DOUBLE_EQ(good.value.segments[0].start.u, 1.0);
    EXPECT_DOUBLE_EQ(good.value.segments[0].start.v, 2.5);
    EXPECT_DOUBLE_EQ(good.value.segments[0].end.u, 3.0);
    EXPECT_DOUBLE_EQ(good.value.segments[0].end.v, 4.0);
    ASSERT_EQ(good.value.polylines.size(), 1U);
    EXPECT_EQ(good.value.polylines[0].points.size(), 3U);
    for (const char* bad : {
             "<line x1=\"abc\" y1=\"0\" x2=\"1\" y2=\"1\"/>", "<line x1=\"1e999\"/>", "<line x1=\"\"/>",
             "<line x1=\"1", "<line x1=1/>", "<line", "<!-- open", "<polyline points=\"0,0 1\"/>",
             "<polyline points=\"0,0 x,1\"/>"}) {
        EXPECT_FALSE(IoPipeline::ImportSvg(WriteFile(tmp.File("in.svg"), std::string("<svg>") + bad)).ok) << bad;
    }

    // Long polylines used to overflow the stack inside std::regex.
    std::string points;
    for (int i = 0; i < 200000; ++i) points += "1.5,2.5 ";
    const auto big = svg("<polyline points=\"" + points + "\"/>");
    ASSERT_TRUE(big.ok) << big.error;
    ASSERT_EQ(big.value.polylines.size(), 1U);
    EXPECT_EQ(big.value.polylines[0].points.size(), 200000U);

    const auto dxf = [&](const std::string& x) {
        return IoPipeline::ImportDxf(WriteFile(
            tmp.File("in.dxf"),
            "  0\r\nLINE\r\n  8\r\nCUT\r\n 10\r\n" + x + "\r\n 20\r\n2\r\n 11\r\n3\r\n 21\r\n4\r\n  0\r\nEOF\r\n"));
    };
    const auto line = dxf(" 1.25");
    ASSERT_TRUE(line.ok) << line.error;
    ASSERT_EQ(line.value.segments.size(), 1U);
    EXPECT_EQ(line.value.segments[0].layer, "CUT");
    EXPECT_DOUBLE_EQ(line.value.segments[0].start.u, 1.25);
    EXPECT_DOUBLE_EQ(line.value.segments[0].end.v, 4.0);
    EXPECT_FALSE(dxf("abc").ok);
    EXPECT_FALSE(dxf("").ok);
    EXPECT_FALSE(dxf("1e999").ok);
}

TEST(IoTest, DxfCurvesBlocksAndUnitsAreRead) {
    using spark3d::kernel::SketchCurveKind;
    TempDir tmp("spark3d_io_dxf");
    // Written as "code value" lines to keep it short.
    const auto dxf = [&](const std::string& pairs) {
        std::string text;
        std::istringstream lines(pairs);
        for (std::string line; std::getline(lines, line);) {
            const auto space = line.find(' ');
            text += line.substr(0, space) + "\n" + line.substr(space + 1) + "\n";
        }
        return IoPipeline::ImportDxf(WriteFile(tmp.File("in.dxf"), text));
    };
    const auto near = [](const spark3d::kernel::Vec2& at, double u, double v) {
        EXPECT_NEAR(at.u, u, 1.0e-6);
        EXPECT_NEAR(at.v, v, 1.0e-6);
    };
    const auto shapes = dxf(
        "0 SECTION\n2 HEADER\n9 $INSUNITS\n70 1\n0 ENDSEC\n"
        "0 SECTION\n2 BLOCKS\n0 BLOCK\n8 0\n2 HOLE\n10 1\n20 1\n0 CIRCLE\n8 0\n10 1\n20 1\n40 2\n0 ENDBLK\n0 ENDSEC\n"
        "0 SECTION\n2 ENTITIES\n"
        "0 LWPOLYLINE\n8 CUT\n90 3\n70 1\n10 0\n20 0\n10 10\n20 0\n42 1\n10 10\n20 10\n"
        "0 ARC\n8 CUT\n10 0\n20 0\n40 5\n50 0\n51 90\n"
        "0 ARC\n8 CUT\n10 0\n20 0\n40 5\n50 0\n51 90\n230 -1\n"
        "0 ELLIPSE\n8 CUT\n10 0\n20 0\n11 8\n21 0\n40 0.5\n41 0\n42 6.283185307179586\n"
        "0 INSERT\n8 HOLES\n2 HOLE\n10 20\n20 30\n41 2\n42 2\n50 90\n70 2\n44 10\n"
        "0 SPLINE\n8 CUT\n70 8\n71 3\n40 0\n40 0\n40 0\n40 0\n40 1\n40 1\n40 1\n40 1\n10 0\n20 0\n10 0\n20 3\n10 3\n20 3\n10 3\n20 0\n"
        "0 SPLINE\n8 CUT\n70 8\n71 2\n40 0\n40 0\n40 0\n40 1\n40 1\n40 1\n41 1\n41 0.7071067811865476\n41 1\n10 1\n20 0\n10 1\n20 1\n10 0\n20 1\n"
        "0 POINT\n8 CUT\n10 7\n20 8\n"
        "0 TEXT\n8 NOTE\n10 0\n20 0\n1 Hello\n"
        "0 POLYLINE\n8 CUT\n70 0\n0 VERTEX\n10 0\n20 0\n0 VERTEX\n10 4\n20 0\n0 VERTEX\n10 4\n20 4\n0 SEQEND\n"
        "0 LINE\n8 SHEET\n67 1\n10 0\n20 0\n11 1\n21 1\n"
        "0 ENDSEC\n0 EOF\n");
    ASSERT_TRUE(shapes.ok) << shapes.error;
    const auto& read = shapes.value;
    EXPECT_DOUBLE_EQ(read.millimetersPerUnit, 25.4);
    EXPECT_EQ(read.segments.size(), 4u); // Two of each polyline
    EXPECT_EQ(read.skipped, (std::map<std::string, int>{{"TEXT", 1}}));
    ASSERT_EQ(read.points.size(), 1u);
    ASSERT_EQ(read.curves.size(), 8u);
    const auto& bulge = read.curves[0].curve;
    ASSERT_EQ(bulge.kind, SketchCurveKind::Arc);
    near(bulge.points[0], 10, 5);
    near(bulge.points[1], 10, 0);
    near(read.curves[1].curve.points[2], 0, 5);
    near(read.curves[2].curve.points[1], 0, 5); // Seen from behind
    near(read.curves[2].curve.points[2], -5, 0);
    EXPECT_EQ(read.curves[3].curve.kind, SketchCurveKind::Ellipse);
    EXPECT_NEAR(read.curves[3].curve.radius, 4.0, 1.0e-9);
    for (const std::size_t i : {4u, 5u}) {
        EXPECT_EQ(read.curves[i].layer, "HOLES");
        ASSERT_EQ(read.curves[i].curve.kind, SketchCurveKind::Circle);
        EXPECT_NEAR(read.curves[i].curve.radius, 4.0, 1.0e-9);
        near(read.curves[i].curve.points[0], 20, i == 4 ? 30 : 40);
    }
    EXPECT_EQ(read.curves[6].curve.kind, SketchCurveKind::ControlSpline);
    for (const auto& at : read.curves[7].curve.points) { // A quarter circle as a rational spline
        EXPECT_NEAR(std::hypot(at.u, at.v), 1.0, 1.0e-9);
    }

    const auto endless = dxf("0 SECTION\n2 BLOCKS\n0 BLOCK\n2 A\n0 INSERT\n2 A\n0 INSERT\n2 A\n0 LINE\n10 0\n20 0\n11 1\n21 1\n"
                             "0 ENDBLK\n0 ENDSEC\n0 SECTION\n2 ENTITIES\n0 INSERT\n2 A\n0 ENDSEC\n0 EOF\n");
    EXPECT_TRUE(endless.ok);
    // Nothing of it can be drawn, so the number of curves alone would never end it.
    const auto hollow = dxf("0 SECTION\n2 BLOCKS\n0 BLOCK\n2 A\n0 INSERT\n2 A\n70 1000\n71 1000\n0 TEXT\n1 Hello\n"
                            "0 ENDBLK\n0 ENDSEC\n0 SECTION\n2 ENTITIES\n0 INSERT\n2 A\n0 ENDSEC\n0 EOF\n");
    ASSERT_TRUE(hollow.ok);
    EXPECT_EQ(hollow.value.skipped.count("Too many curves"), 1u);
    EXPECT_FALSE(IoPipeline::ImportDxf(WriteFile(tmp.File("binary.dxf"), "AutoCAD Binary DXF\r\n\x1a")).ok);
    EXPECT_FALSE(IoPipeline::ImportDxf(WriteFile(tmp.File("words.dxf"), "Hello\nWorld\n")).ok);
}

TEST(IoTest, DxfTextsAndDimensionsAreReadForShowing) {
    using spark3d::io::DrawingNotes;
    using spark3d::io::TextAcross;
    using spark3d::io::TextUp;
    TempDir tmp("spark3d_io_dxf_notes");
    std::string text;
    std::istringstream lines(
        "0 SECTION\n2 BLOCKS\n"
        "0 BLOCK\n2 *D1\n10 0\n20 0\n0 LINE\n8 0\n10 0\n20 9\n11 40\n21 9\n0 SOLID\n8 0\n10 0\n20 9\n11 2\n21 9.5\n12 2\n22 8.5\n"
        "0 POINT\n8 Defpoints\n10 0\n20 0\n"
        "0 MTEXT\n8 0\n10 20\n20 11\n40 2.5\n71 5\n1 \\A1;%%c40{\\H0.7x;\\S+0.1^ -0.2;}\n0 ENDBLK\n"
        "0 BLOCK\n2 TITLE\n10 0\n20 0\n0 TEXT\n8 0\n10 1\n20 1\n40 3\n1 Shaft\n0 ENDBLK\n0 ENDSEC\n"
        "0 SECTION\n2 ENTITIES\n0 LINE\n8 CUT\n10 0\n20 0\n11 40\n21 0\n"
        "0 DIMENSION\n8 DIM\n2 *D1\n10 0\n20 9\n11 20\n21 11\n70 32\n"
        "0 INSERT\n8 FRAME\n2 TITLE\n10 100\n20 0\n41 2\n42 2\n50 90\n66 1\n"
        "0 ATTRIB\n8 FRAME\n10 5\n20 6\n40 4\n2 REV\n1 B\n0 ATTRIB\n8 FRAME\n10 5\n20 6\n40 4\n2 ID\n1 hidden\n70 1\n0 SEQEND\n"
        "0 INSERT\n8 FRAME\n2 TITLE\n10 50\n20 0\n41 -1\n"
        "0 TEXT\n8 NOTE\n10 1\n20 2\n11 8\n21 9\n40 5\n50 30\n72 2\n73 3\n1 %%uM6%%u x 45%%d \xb1 1\n"
        "0 MTEXT\n8 NOTE\n10 3\n20 4\n40 5\n11 0\n21 1\n3 {\\fArial|b1;Break\\~edges}\\P\\U+2300 \n1 5\\\\6 1\\S1/2; ^ \n101 Embedded Object\n11 7\n"
        "0 DIMENSION\n8 DIM\n2 *D9\n0 LEADER\n8 DIM\n0 ENDSEC\n0 EOF\n");
    for (std::string line; std::getline(lines, line);) {
        const auto space = line.find(' ');
        text += line.substr(0, space) + "\r\n" + line.substr(space + 1) + "\r\n";
    }
    const auto file = WriteFile(tmp.File("notes.dxf"), text);

    // A sketch gets only what is to be cut, as before.
    const auto plain = IoPipeline::ImportDxf(file);
    ASSERT_TRUE(plain.ok) << plain.error;
    EXPECT_EQ(plain.value.segments.size(), 1U);
    EXPECT_TRUE(plain.value.texts.empty());
    EXPECT_EQ(plain.value.skipped, (std::map<std::string, int>{{"DIMENSION", 2}, {"LEADER", 1}, {"MTEXT", 1}, {"TEXT", 3}}));

    const auto read = IoPipeline::ImportDxf(file, DrawingNotes::Read);
    ASSERT_TRUE(read.ok) << read.error;
    EXPECT_EQ(read.value.skipped, (std::map<std::string, int>{{"DIMENSION", 1}, {"LEADER", 1}})) << "One has no picture.";
    ASSERT_EQ(read.value.segments.size(), 5U); // Two lines and an arrow
    EXPECT_EQ(read.value.segments[1].layer, "DIM");
    EXPECT_DOUBLE_EQ(read.value.segments[2].end.v, 9.5);
    EXPECT_TRUE(read.value.points.empty());

    const auto& texts = read.value.texts;
    ASSERT_EQ(texts.size(), 6U);
    EXPECT_EQ(texts[0].words, "\u230040+0.1 -0.2");
    EXPECT_EQ(texts[0].layer, "DIM");
    EXPECT_EQ(texts[0].across, TextAcross::Center);
    EXPECT_EQ(texts[0].up, TextUp::Middle);
    EXPECT_DOUBLE_EQ(texts[0].at.u, 20.0);
    EXPECT_DOUBLE_EQ(texts[0].height, 2.5);
    EXPECT_EQ(texts[1].words, "Shaft"); // In a block that is turned and twice as large
    EXPECT_NEAR(texts[1].at.u, 98.0, 1.0e-9);
    EXPECT_NEAR(texts[1].at.v, 2.0, 1.0e-9);
    EXPECT_NEAR(texts[1].height, 6.0, 1.0e-9);
    EXPECT_NEAR(texts[1].angleDegrees, 90.0, 1.0e-9);
    EXPECT_EQ(texts[2].words, "B");
    EXPECT_EQ(texts[3].words, "Shaft"); // In a mirrored block
    EXPECT_NEAR(texts[3].at.u, 49.0, 1.0e-9);
    EXPECT_NEAR(std::remainder(texts[3].angleDegrees, 360.0), 0.0, 1.0e-9);
    EXPECT_EQ(texts[3].across, TextAcross::Right);
    EXPECT_EQ(texts[4].words, "M6 x 45\u00b0 \u00b1 1"); // The file is from before UTF-8.
    EXPECT_EQ(texts[4].across, TextAcross::Right);
    EXPECT_EQ(texts[4].up, TextUp::Top);
    EXPECT_DOUBLE_EQ(texts[4].at.u, 8.0);
    EXPECT_NEAR(texts[4].angleDegrees, 30.0, 1.0e-9);
    EXPECT_EQ(texts[5].words, "Break edges\n\u2300 5\\6 1 1/2 ^");
    EXPECT_EQ(texts[5].up, TextUp::Top);
    EXPECT_NEAR(texts[5].angleDegrees, 90.0, 1.0e-9);
}

TEST(IoTest, SvgShapesPathsAndGroupsAreRead) {
    using spark3d::kernel::SketchCurveKind;
    TempDir tmp("spark3d_io_svg");
    const auto svg = [&](const std::string& head, const std::string& body) {
        return IoPipeline::ImportSvg(WriteFile(tmp.File("in.svg"), "<?xml version=\"1.0\"?><!DOCTYPE svg><svg " + head + ">" + body + "</svg>"));
    };
    const auto near = [](const spark3d::kernel::Vec2& at, double u, double v) {
        EXPECT_NEAR(at.u, u, 1.0e-6);
        EXPECT_NEAR(at.v, v, 1.0e-6);
    };
    const auto read = svg("width=\"100mm\" viewBox=\"0 0 200 100\"",
                          "<style><![CDATA[ a > b {} ]]></style><defs><circle r=\"9\"/></defs>"
                          "<g transform=\"translate(10, 5) scale(2)\"><circle cx='1' cy='1' r='3'/><g><line x2='1'/></g></g>"
                          "<line x2='1'/><rect width='10' height='6' rx='1'/><text>Hi</text><circle r='4' style='display: none'/>"
                          "<path d='M0,0h10v5L0 5zM0 0C0 3 3 3 3 0S6-3 6 0q1 1 2 0t2 0A5 5 0 01 20 0a2 1 0 1 0 1 0'/>");
    ASSERT_TRUE(read.ok) << read.error;
    EXPECT_NEAR(read.value.millimetersPerUnit, 0.5, 1.0e-12);
    EXPECT_EQ(read.value.skipped.at("text"), 1);
    EXPECT_EQ(read.value.segments.size(), 10u); // Two lines, four sides and four of the path
    near(read.value.segments[0].end, 12, 5);
    near(read.value.segments[1].end, 1, 0);
    ASSERT_EQ(read.value.curves.size(), 11u);
    EXPECT_NEAR(read.value.curves[0].curve.radius, 6.0, 1.0e-9);
    near(read.value.curves[0].curve.points[0], 12, 7);
    EXPECT_EQ(read.value.curves[1].curve.kind, SketchCurveKind::Arc); // A corner of the rectangle
    near(read.value.curves[1].curve.points[0], 9, 1);
    EXPECT_EQ(read.value.curves[5].curve.kind, SketchCurveKind::ControlSpline);
    near(read.value.curves[6].curve.points[1], 3, -3); // Mirrored from the piece before
    const auto& half = read.value.curves[9].curve;
    ASSERT_EQ(half.kind, SketchCurveKind::Arc);
    near(half.points[0], 15, 0);
    near(half.points[1], 10, 0);
    EXPECT_EQ(read.value.curves[10].curve.kind, SketchCurveKind::Spline);
    near(read.value.curves[10].curve.points.back(), 21, 0);
    for (const char* bad : {"<path d='M0 0 L1'/>", "<path d='5 5'/>", "<path d='M0 0 X'/>", "<g transform='turn(3)'/>", "<circle r='x'/>"}) {
        EXPECT_FALSE(svg("", bad).ok) << bad;
    }
}

TEST(IoTest, ImportersReportGarbageAndFoldersAsErrors) {
    TempDir tmp("spark3d_io_garbage");
    std::string noise;
    for (std::uint32_t i = 0, x = 7; i < 4096; ++i) {
        x = x * 1103515245U + 12345U;
        noise.push_back(static_cast<char>(x >> 16));
    }
    const auto expectAllFail = [](const std::filesystem::path& p) {
        EXPECT_FALSE(IoPipeline::ImportObj(p).ok);
        EXPECT_FALSE(IoPipeline::ImportPly(p).ok);
        EXPECT_FALSE(IoPipeline::ImportGltf(p).ok);
        EXPECT_FALSE(IoPipeline::Import3mf(p).ok);
        EXPECT_FALSE(IoPipeline::ImportStl(p).ok);
        EXPECT_FALSE(IoPipeline::ImportBrep(p).ok);
        EXPECT_FALSE(IoPipeline::ImportStep(p).ok);
        EXPECT_FALSE(IoPipeline::ImportIges(p).ok);
    };
    expectAllFail(WriteFile(tmp.File("noise.bin"), noise));
    expectAllFail(WriteFile(tmp.File("empty.bin"), ""));
    std::filesystem::create_directories(tmp.File("folder"));
    expectAllFail(tmp.File("folder"));
    EXPECT_FALSE(IoPipeline::ImportSvg(tmp.File("folder")).ok);
    EXPECT_FALSE(IoPipeline::ImportDxf(tmp.File("folder")).ok);
}

TEST(IoTest, Hlr2dDrawingsSvgPdfDxfAnd3dPdfExport) {
    TempDir tmp("spark3d_io_drawings");
    const auto box = KernelAdapter::MakeBox(40.0, 20.0, 15.0);
    ASSERT_TRUE(box.ok);

    const auto dwg = IoPipeline::ProjectOrthographic(box.value, OrthoView::Isometric);
    ASSERT_TRUE(dwg.ok) << dwg.error;
    EXPECT_FALSE(dwg.value.visibleSharp.empty());

    // SVG export + import round-trip
    const auto svgPath = tmp.File("iso.svg");
    ASSERT_TRUE(IoPipeline::ExportDrawingSvg(dwg.value, svgPath, "Iso View").ok);
    const auto svgData = IoPipeline::ImportSvg(svgPath);
    ASSERT_TRUE(svgData.ok) << svgData.error;
    EXPECT_FALSE(svgData.value.polylines.empty());

    // 2D PDF export (libHaru)
    const auto pdf2dPath = tmp.File("iso_2d.pdf");
    const auto pdf2dRes = IoPipeline::ExportDrawingPdf2D(dwg.value, pdf2dPath, "Spark Designer 2D");
    ASSERT_TRUE(pdf2dRes.ok) << pdf2dRes.error;
    EXPECT_TRUE(ReadAllText(pdf2dPath).starts_with("%PDF-"));

    // DXF export + import round-trip
    const auto dxfPath = tmp.File("iso.dxf");
    ASSERT_TRUE(IoPipeline::ExportDrawingDxf(dwg.value, dxfPath).ok);
    const auto dxfData = IoPipeline::ImportDxf(dxfPath);
    ASSERT_TRUE(dxfData.ok) << dxfData.error;
    EXPECT_FALSE(dxfData.value.segments.empty());

    // 3D PDF export-only (libHaru + ECMA-363 U3D stream)
    AssemblyDocument doc;
    doc.name = "Bracket3D";
    doc.roots.push_back({"Bracket", box.value, {}, false, {}, {}});
    const auto pdf3dPath = tmp.File("assembly_3d.pdf");
    const auto pdf3dRes = IoPipeline::Export3dPdf(doc, pdf3dPath, "Spark Designer 3D PDF");
    ASSERT_TRUE(pdf3dRes.ok) << pdf3dRes.error;
    const std::string pdfBytes = ReadAllText(pdf3dPath);
    EXPECT_TRUE(pdfBytes.starts_with("%PDF-"));
    EXPECT_NE(pdfBytes.find("/3D"), std::string::npos);
}

#if !defined(_WIN32)
TEST(TextParsingTest, NumbersReadTheSameOnTablets) {
    using spark3d::io::detail::ParseDouble;
    using spark3d::io::detail::ParseDoubleWithStrtod;
    for (const char* text : {"0", "-0.5", "12.75", ".5", "5.", "1e3", "-2.5E-4", "0.1", "1.7976931348623157e308",
                             "123456789.123456789", "1e999", "1e-999", "", "-", "--1", "1.2.3", "1e", "1,5",
                             " 1", "1 ", "0x10", "nan", "inf", "1a"}) {
        EXPECT_EQ(ParseDoubleWithStrtod(text), ParseDouble(text)) << '"' << text << '"';
    }
    EXPECT_EQ(ParseDouble("+1"), 1.0);
}
#endif

TEST(SlicerProjectTest, EverySlicerGetsThePartAndItsRegions) {
    using spark3d::io::Slicer;
    const TempDir dir("spark3d_slicer_project_test");
    spark3d::io::SlicerProject project;
    project.name = "Bracket & <lid>";
    project.body = spark3d::io::SurfaceForPrinting(KernelAdapter::MakeBox(60.0, 20.0, 10.0, {0.0, 0.0, -4.0}).value);
    ASSERT_EQ(project.body.points.size(), 8U); // The faces share their corners.
    // The region reaches out of the part on all sides.
    project.regions.push_back({spark3d::io::SurfaceForPrinting(KernelAdapter::MakeBox(20.0, 30.0, 30.0, {-5.0, -5.0, -14.0}).value), 0.6});
    for (const auto& [slicer, name, objects] : {std::tuple{Slicer::PrusaSlicer, "prusa.3mf", 1U}, std::tuple{Slicer::OrcaSlicer, "orca.3mf", 2U},
                                                std::tuple{Slicer::Cura, "cura.3mf", 2U}}) {
        SCOPED_TRACE(name);
        const auto written = spark3d::io::WriteSlicerProject(project, slicer, dir.File(name));
        ASSERT_TRUE(written) << written.error;
        const auto parts = spark3d::io::Read3mf(dir.File(name));
        ASSERT_TRUE(parts) << parts.error;
        ASSERT_EQ(parts.value.size(), objects);
        EXPECT_EQ(parts.value.front().name, project.name);
        double low = 1.0e9;
        double high = -1.0e9;
        for (const auto& part : parts.value) {
            for (const auto& p : part.mesh.points) {
                low = std::min(low, p.z);
                high = std::max(high, p.z);
            }
        }
        EXPECT_NEAR(low, 0.0, 1.0e-6); // On the bed
        EXPECT_NEAR(high, 10.0, 1.0e-6);
    }
    EXPECT_FALSE(spark3d::io::WriteSlicerProject({}, Slicer::Cura, dir.File("empty.3mf")));
}

} // namespace
