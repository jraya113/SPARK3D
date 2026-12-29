#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/presentation/presentation_engine.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace {

using spark3d::io::AssemblyDocument;
using spark3d::kernel::KernelAdapter;
using spark3d::presentation::BuildStep;
using spark3d::presentation::PresentationDocument;
using spark3d::presentation::PresentationEngine;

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
    [[nodiscard]] std::filesystem::path File(const char* f) const { return path_ / f; }

private:
    std::filesystem::path path_;
};

std::string ReadAll(const std::filesystem::path& p) {
    std::ifstream ifs(p, std::ios::binary);
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

TEST(PresentationTest, SequenceSerializationAndLivingModelSync) {
    PresentationDocument doc;
    doc.id = "asm_doc_1";
    doc.title = "Gearbox Assembly";
    doc.revision = "B";
    doc.partCatalog.push_back({"body_housing", "Housing", "GB-001", "AL-6061", 1});
    doc.partCatalog.push_back({"body_cover", "Top Cover", "GB-002", "AL-6061", 1});

    BuildStep s2;
    s2.id = "step_2";
    s2.orderIndex = 20;
    s2.title = "Install Cover";
    s2.instructionText = "Lower cover onto housing and torque M6 bolts.";
    s2.durationSec = 12.5;
    s2.camera.position = {120.0, -90.0, 80.0};
    s2.partStates.push_back({
        "body_cover",
        true,
        {{0.0, {0.0, 0.0, 50.0}, {0.0, 0.0, 0.0}}, {2.0, {0.0, 0.0, 0.0}, {0.0, 0.0, 0.0}}},
        {0.0, 0.0, 1.0},
        50.0,
    });
    s2.callouts.push_back({"c1", "body_cover", {10.0, 10.0, 20.0}, {30.0, 30.0, 45.0}, "M6x20"});
    s2.torqueSpecs.push_back({"M6-1", 10.5, 5.0, "Star pattern"});
    s2.tools.push_back({"t1", "Torque Wrench", "5-25 Nm", false});
    s2.tools.push_back({"f1", "Base Jig", "Fixture A", true});
    s2.consumables.push_back({"m1", "Loctite 243", "2 drops"});

    BuildStep s1;
    s1.id = "step_1";
    s1.orderIndex = 10;
    s1.title = "Seat Housing";
    s1.instructionText = "Place housing in Fixture A.";
    s1.partStates.push_back({"body_housing", true, {}, {0.0, 0.0, 1.0}, 0.0});

    // Add out of order to verify SortSteps.
    PresentationEngine::AddOrUpdateStep(doc, s2);
    PresentationEngine::AddOrUpdateStep(doc, s1);
    ASSERT_EQ(doc.steps.size(), 2U);
    EXPECT_EQ(doc.steps[0].id, "step_1");
    EXPECT_EQ(doc.steps[1].id, "step_2");

    // Round-trip JSON serialization.
    const auto jsonText = PresentationEngine::SerializeJson(doc);
    ASSERT_TRUE(jsonText.ok) << jsonText.error;
    const auto loaded = PresentationEngine::DeserializeJson(jsonText.value);
    ASSERT_TRUE(loaded.ok) << loaded.error;
    EXPECT_EQ(loaded.value.title, "Gearbox Assembly");
    EXPECT_EQ(loaded.value.revision, "B");
    ASSERT_EQ(loaded.value.steps.size(), 2U);
    EXPECT_EQ(loaded.value.steps[1].torqueSpecs[0].valueNm, 10.5);
    EXPECT_EQ(loaded.value.steps[1].consumables[0].name, "Loctite 243");
    EXPECT_EQ(loaded.value.steps[1].partStates[0].transformPath.size(), 2U);

    // Living-model sync flags stale step when a referenced CAD part ID disappears.
    PresentationDocument copy = loaded.value;
    EXPECT_TRUE(PresentationEngine::SyncWithLivingModel(copy, {"body_housing", "body_cover"}).empty());
    const auto stale = PresentationEngine::SyncWithLivingModel(copy, {"body_housing"});
    ASSERT_EQ(stale.size(), 1U);
    EXPECT_EQ(stale[0], "step_2");

    // MBOM / BOP generation.
    const auto mbom = PresentationEngine::GenerateMbom(doc);
    ASSERT_EQ(mbom.size(), 2U);
    EXPECT_EQ(mbom[0].firstStepId, "step_1");
    const auto bop = PresentationEngine::GenerateBop(doc);
    ASSERT_EQ(bop.size(), 2U);
    EXPECT_NE(bop[1].torqueSpecs.find("10.5 Nm"), std::string::npos);
    EXPECT_NE(bop[1].toolsAndFixtures.find("[Fixture] Base Jig"), std::string::npos);
}

TEST(PresentationTest, CollisionDetectionAndAutoSequencing) {
    // Bottom plate at z=[0, 10], top cap at z=[12, 22].
    const auto bottom = KernelAdapter::MakeBox(40.0, 40.0, 10.0, {0.0, 0.0, 0.0});
    const auto top = KernelAdapter::MakeBox(40.0, 40.0, 10.0, {0.0, 0.0, 12.0});
    ASSERT_TRUE(bottom.ok && top.ok);

    const auto clearCheck = PresentationEngine::CheckClearance(top.value, bottom.value, "top", "bottom");
    ASSERT_TRUE(clearCheck.ok) << clearCheck.error;
    EXPECT_FALSE(clearCheck.value.hasCollision);
    EXPECT_NEAR(clearCheck.value.minClearance, 2.0, 1.0e-3);

    // Pulling `bottom` upward (+Z) by 30 mm must collide with `top`.
    const std::map<std::string, spark3d::kernel::Shape> parts{
        {"bottom", bottom.value},
        {"top", top.value},
    };
    const auto bottomSweep = PresentationEngine::CheckInsertionSweep(
        bottom.value, "bottom", {0.0, 0.0, 1.0}, 30.0, 15, parts);
    EXPECT_FALSE(bottomSweep.empty());

    // Pulling `top` upward (+Z) by 30 mm must be completely collision-free.
    const auto topSweep = PresentationEngine::CheckInsertionSweep(
        top.value, "top", {0.0, 0.0, 1.0}, 30.0, 15, parts);
    EXPECT_TRUE(topSweep.empty());

    // Auto-sequencing along +Z extraction vector must extract `top` before `bottom`.
    const auto seq = PresentationEngine::AutoSequenceParts(parts, {0.0, 0.0, 1.0}, 30.0, 15);
    ASSERT_EQ(seq.size(), 2U);
    EXPECT_EQ(seq[0], "top");
    EXPECT_EQ(seq[1], "bottom");
}

TEST(PresentationTest, TouchingPartsCanBeSequenced) {
    // A cap resting on a plate, beside a wall that it touches all the way up.
    const std::map<std::string, spark3d::kernel::Shape> parts{
        {"a_plate", KernelAdapter::MakeBox(40.0, 40.0, 10.0).value},
        {"b_cap", KernelAdapter::MakeBox(40.0, 40.0, 10.0, {0.0, 0.0, 10.0}).value},
        {"c_wall", KernelAdapter::MakeBox(10.0, 40.0, 60.0, {40.0, 0.0, 0.0}).value},
    };
    const auto contact = PresentationEngine::CheckClearance(
        parts.at("b_cap"), parts.at("a_plate"), "b_cap", "a_plate");
    ASSERT_TRUE(contact.ok) << contact.error;
    EXPECT_FALSE(contact.value.hasCollision);
    EXPECT_TRUE(contact.value.isContact);
    EXPECT_TRUE(PresentationEngine::CheckClearance(
                    parts.at("b_cap"), parts.at("a_plate"), "b_cap", "a_plate", 0.5)
                    .value.hasCollision);

    const auto seq = PresentationEngine::AutoSequenceParts(parts, {0.0, 0.0, 1.0}, 30.0, 6);
    ASSERT_EQ(seq.size(), 3U);
    EXPECT_EQ(seq[0], "b_cap");
}

TEST(PresentationTest, SlidingContactDoesNotBlockSequencing) {
    // A pin that fits its blind hole exactly, under a lid that rests on the block.
    const auto block = KernelAdapter::MakeBox(20.0, 20.0, 20.0);
    const auto pin = KernelAdapter::MakeCylinder(4.0, 10.0, {{10.0, 10.0, 10.0}, {0.0, 0.0, 1.0}});
    const auto lid = KernelAdapter::MakeBox(20.0, 20.0, 5.0, {0.0, 0.0, 20.0});
    const auto housing = KernelAdapter::Boolean(block.value, pin.value, spark3d::kernel::BooleanOp::Cut);
    ASSERT_TRUE(housing.ok) << housing.error;
    const std::map<std::string, spark3d::kernel::Shape> parts{
        {"a_housing", housing.value}, {"b_pin", pin.value}, {"c_lid", lid.value}};

    const auto seq = PresentationEngine::AutoSequenceParts(parts, {0.0, 0.0, 1.0}, 40.0, 10);
    EXPECT_EQ(seq, (std::vector<std::string>{"c_lid", "b_pin", "a_housing"}));
}

TEST(PresentationTest, SequencingManyPartsIsFastAndCanBeCancelled) {
    std::map<std::string, spark3d::kernel::Shape> parts;
    std::vector<std::string> expected;
    constexpr int kLevels = 40;
    for (int i = 0; i < kLevels; ++i) {
        // Named so that the lowest plate comes first in the map, which is the slowest order.
        const std::string id = "p" + std::to_string(100 + i);
        parts[id] = KernelAdapter::MakeBox(30.0, 30.0, 2.0, {0.0, 0.0, 5.0 * i}).value;
        expected.insert(expected.begin(), id);
    }
    const auto start = std::chrono::steady_clock::now();
    EXPECT_EQ(PresentationEngine::AutoSequenceParts(parts, {0.0, 0.0, 2.0}, 200.0, 40), expected);
    const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - start;
    RecordProperty("seconds", std::to_string(elapsed.count()));

    const std::atomic<bool> cancelled{true};
    EXPECT_TRUE(PresentationEngine::AutoSequenceParts(parts, {0.0, 0.0, 1.0}, 200.0, 40, &cancelled).empty());

    // Without a usable direction nothing can collide, so the parts keep their order.
    EXPECT_EQ(PresentationEngine::AutoSequenceParts(parts, {0.0, 0.0, 0.0}, 200.0, 40).front(), "p100");
}

TEST(PresentationTest, PublishesInteractiveHtmlAndPrintablePdf) {
    TempDir tmp("spark3d_pres_publish");
    const auto block = KernelAdapter::MakeBox(30.0, 20.0, 15.0);
    ASSERT_TRUE(block.ok);

    AssemblyDocument asmDoc;
    asmDoc.name = "DemoBlock";
    asmDoc.roots.push_back({"Block", block.value, {}, false, {}, {}});

    PresentationDocument doc;
    doc.title = "Demo Work Instructions";
    doc.partCatalog.push_back({"body_1", "Block", "DM-100", "Steel", 1});
    BuildStep step;
    step.id = "step_1";
    step.orderIndex = 1;
    step.title = "Mount Block";
    step.instructionText = "Secure block on fixture.";
    step.partStates.push_back({"body_1", true, {}, {0, 0, 1}, 0.0});
    step.torqueSpecs.push_back({"M8", 22.0, 5.0, ""});
    doc.steps.push_back(step);

    const auto htmlPath = tmp.File("manual.html");
    const auto htmlRes = PresentationEngine::ExportInteractiveHtml(doc, asmDoc, htmlPath);
    ASSERT_TRUE(htmlRes.ok) << htmlRes.error;
    const std::string html = ReadAll(htmlPath);
    EXPECT_NE(html.find("SPARK3D_GLB_BASE64"), std::string::npos);
    EXPECT_NE(html.find("Mount Block"), std::string::npos);

    const auto pdfPath = tmp.File("manual.pdf");
    const auto pdfRes = PresentationEngine::ExportWorkInstructionPdf(doc, pdfPath);
    ASSERT_TRUE(pdfRes.ok) << pdfRes.error;
    EXPECT_TRUE(ReadAll(pdfPath).starts_with("%PDF-"));
}

TEST(PresentationTest, HtmlExportTreatsDocumentTextAsPlainText) {
    TempDir tmp("spark3d_pres_html_injection");
    const auto block = KernelAdapter::MakeBox(10.0, 10.0, 10.0);
    ASSERT_TRUE(block.ok);
    AssemblyDocument asmDoc;
    asmDoc.roots.push_back({"Block", block.value, {}, false, {}, {}});

    const std::string scriptBreakout = "</script><script>document.pwned=1</script>";
    const std::string imageHandler = "<img src=x onerror=document.pwned=2>";
    PresentationDocument doc;
    doc.title = scriptBreakout;
    doc.revision = imageHandler;
    doc.partCatalog.push_back({"body_1", imageHandler, scriptBreakout, imageHandler, 1});
    BuildStep step;
    step.id = "step_1";
    step.title = imageHandler;
    step.instructionText = scriptBreakout + "\xFF"; // also not valid UTF-8
    step.tools.push_back({"t1", imageHandler, scriptBreakout, false});
    step.consumables.push_back({"c1", scriptBreakout, imageHandler});
    doc.steps.push_back(step);

    const auto path = tmp.File("manual.html");
    const auto res = PresentationEngine::ExportInteractiveHtml(doc, asmDoc, path);
    ASSERT_TRUE(res.ok) << res.error;
    const std::string html = ReadAll(path);

    // Exactly one script element exists, and no document text became markup.
    const auto count = [&html](const std::string& needle) {
        std::size_t n = 0;
        for (auto pos = html.find(needle); pos != std::string::npos; pos = html.find(needle, pos + 1)) {
            ++n;
        }
        return n;
    };
    EXPECT_EQ(count("<script"), 1U);
    EXPECT_EQ(count("</script"), 1U);
    EXPECT_EQ(count("<img"), 0U);
    EXPECT_EQ(count("innerHTML"), 0U);
    EXPECT_NE(html.find("\\u003c/script>"), std::string::npos);

    // The policy allows only the script that carries this file's nonce.
    const std::string marker = "script-src 'nonce-";
    const auto at = html.find(marker);
    ASSERT_NE(at, std::string::npos);
    const std::string nonce = html.substr(at + marker.size(), 32);
    EXPECT_EQ(nonce.find_first_not_of("0123456789abcdef"), std::string::npos);
    EXPECT_NE(html.find("<script nonce=\"" + nonce + "\">"), std::string::npos);
    EXPECT_LT(at, html.find("<title>"));

    // No false claim of a 3D view, and a second export gets its own nonce.
    EXPECT_EQ(html.find("nteractive 3D"), std::string::npos);
    const auto second = tmp.File("manual2.html");
    ASSERT_TRUE(PresentationEngine::ExportInteractiveHtml(doc, asmDoc, second).ok);
    EXPECT_EQ(ReadAll(second).find(nonce), std::string::npos);
}

TEST(PresentationTest, HtmlExportLeavesOtherFilesAlone) {
    TempDir tmp("spark3d_pres_html_files");
    const auto block = KernelAdapter::MakeBox(10.0, 10.0, 10.0);
    ASSERT_TRUE(block.ok);
    AssemblyDocument asmDoc;
    asmDoc.roots.push_back({"Block", block.value, {}, false, {}, {}});
    std::ofstream(tmp.File("manual_tmp.glb")) << "mine";

    const auto path = tmp.File("manual.html");
    const auto res = PresentationEngine::ExportInteractiveHtml({}, asmDoc, path);
    ASSERT_TRUE(res.ok) << res.error;
    EXPECT_EQ(ReadAll(tmp.File("manual_tmp.glb")), "mine");
    const std::string html = ReadAll(path);
    EXPECT_NE(html.find("SPARK3D_GLB_BASE64 = \"Z2xURg"), std::string::npos) << "a GLB file starts with glTF";
    EXPECT_NE(html.find("embedded, not displayed"), std::string::npos);
}

TEST(PresentationTest, HtmlExportWithoutFacesHasNoModel) {
    TempDir tmp("spark3d_pres_html_empty");
    const auto path = tmp.File("manual.html");
    const auto res = PresentationEngine::ExportInteractiveHtml({}, AssemblyDocument{}, path);
    ASSERT_TRUE(res.ok) << res.error;
    EXPECT_NE(ReadAll(path).find("Model data (GLB): none"), std::string::npos);
}

#ifdef __linux__ // Only Linux has a file that is always full.
TEST(PresentationTest, HtmlExportSaysWhenTheDiskIsFull) {
    if (!std::filesystem::exists("/dev/full")) {
        GTEST_SKIP() << "/dev/full does not exist here";
    }
    const auto res = PresentationEngine::ExportInteractiveHtml({}, AssemblyDocument{}, "/dev/full");
    EXPECT_FALSE(res.ok);
    EXPECT_FALSE(res.error.empty());
}
#endif

} // namespace
