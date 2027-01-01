// Welds in STEP files.
#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "weld_document_fixture.hpp"

#include <filesystem>

namespace {

using namespace spark3d;
using namespace spark3d::document;

class WeldFileTest : public tests::WeldDocumentTest {};

TEST_F(WeldFileTest, AStepFileKeepsTheVolumeOfEachWeld) {
    const auto plate = Box({-100, -100, -10}, {200, 200, 10});
    const auto post = Box({0, 0, 0}, {50, 50, 80});
    const auto next = Box({100, -100, -10}, {100, 200, 10});
    Add(Weld(WeldKind::Fillet, post, {1, 0, 0}, plate, {0, 0, 1}, {{param::kLeg, 6}, {param::kAllAround, 1}, {param::kBulge, 0.5}}));
    Add(Weld(WeldKind::V, plate, {0, 0, 1}, next, {0, 0, 1}, {{param::kRootFace, 2}, {param::kAngleDeg, 60}}));
    io::AssemblyDocument file;
    for (const auto& body : session.ListBodies()) {
        io::AssemblyNode node;
        node.name = body.id;
        node.shape = session.GetBodyShape(body.id).value;
        file.roots.push_back(node);
    }
    ASSERT_EQ(file.roots.size(), 5u);
    const auto path = std::filesystem::path(::testing::TempDir()) / "welds.step";
    ASSERT_TRUE(io::IoPipeline::ExportStep(file, path));
    const auto back = io::IoPipeline::ImportStep(path);
    std::filesystem::remove(path);
    ASSERT_TRUE(back) << back.error;
    ASSERT_EQ(back.value.roots.size(), file.roots.size());
    for (std::size_t i = 0; i < file.roots.size(); ++i) {
        const auto volume = kernel::KernelAdapter::ComputeVolume(back.value.roots[i].shape);
        ASSERT_TRUE(volume);
        const double before = Volume(file.roots[i].name);
        EXPECT_NEAR(volume.value, before, 1.0e-5 * before) << file.roots[i].name;
    }
}

} // namespace
