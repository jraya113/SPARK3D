// Scripts that build and change a part.
#include "spark3d/document/document_session.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/program_end.hpp"
#include "spark3d/services/automation/model_api.hpp"
#include "spark3d/services/scripting/script_runner.hpp"
#include "spark3d/sketch/sketch_editor.hpp"

#include <QCoreApplication>

#include <gtest/gtest.h>

#include <chrono>
#include <memory>
#include <numbers>
#include <thread>

namespace {

using namespace spark3d::document;
using spark3d::kernel::KernelAdapter;
using spark3d::services::automation::ModelApi;
using spark3d::services::scripting::ScriptResult;
using spark3d::services::scripting::ScriptRunner;

class ScriptTest : public ::testing::Test {
protected:
    ScriptTest() { session.SetSketchSolver(spark3d::sketch::SolveConstraints); }

    ScriptResult Run(const char* script) { return RunOn(session, QString::fromUtf8(script)); }
    ScriptResult RunOn(ICommandSession& document, const QString& script) {
        output.clear();
        return runner.Run(script, document, [this](const QString& text) { output << text; });
    }
    double Volume(const std::string& body = "body_1") const { return session.GetBodyVolume(body).value; }

    DocumentSession session;
    ScriptRunner runner;
    QStringList output;
};

} // namespace

TEST_F(ScriptTest, BuildsAPart) {
    const auto result = Run(R"(
        model.setParameters({ width: 60, depth: "width / 2" });
        const plate = model.box("width", "depth", 5).body;
        for (const x of [-20, 0, 20]) {
            model.hole(plate.face("top"), 6, { at: [30 + x, 15, 5] });
        }
        const upright = plate.edges(e => e.kind === "line" && Math.abs(e.end[2] - e.start[2]) > 1);
        model.fillet(upright, 3);
        print("Volume", plate.volume.toFixed(1), plate.size);
    )");
    ASSERT_TRUE(result.ok) << result.error.toStdString() << " in line " << result.line;
    const double pi = std::numbers::pi;
    const double expected = (1800.0 - (4.0 - pi) * 9.0 - 3.0 * 9.0 * pi) * 5.0;
    EXPECT_NEAR(Volume(), expected, 1e-3);
    ASSERT_EQ(output.size(), 1);
    EXPECT_EQ(output[0], QStringLiteral("Volume %1 [60,30,5]").arg(expected, 0, 'f', 1));
    EXPECT_EQ(session.ListFeatures().size(), 5u);
}

TEST_F(ScriptTest, SeveralShapesOfASketchGoIntoOneList) {
    for (const char* script : {R"(model.sketch("XY", { kind: "circle", center: [0, 0], diameter: 9 }, { kind: "circle", center: [0, 0], diameter: 5 });)",
                               R"(const c = d => ({ kind: "circle", center: [0, 0], diameter: d }); model.sketch("XY", c(9), c(7), c(5));)"}) {
        const auto result = Run(script);
        EXPECT_FALSE(result.ok);
        EXPECT_TRUE(result.error.contains("one list")) << result.error.toStdString();
    }
    const auto right = Run(R"(
        const c = d => ({ kind: "circle", center: [0, 0], diameter: d });
        model.extrude(model.sketch("XY", [c(9), c(5)], { name: "Ring" }), 2);
    )");
    EXPECT_TRUE(right.ok) << right.error.toStdString();
}

// What an AI assistant does with a part from a STEP file: it measures the shape, builds it again
// beside the original and compares the two.
TEST_F(ScriptTest, RebuildsAnImportedPartWithFeatures) {
    DocumentSession other;
    other.SetSketchSolver(spark3d::sketch::SolveConstraints);
    ASSERT_TRUE(RunOn(other, QStringLiteral(R"(
        const base = model.extrude(model.sketch("XY", { kind: "rectangle", center: [0, 0], width: 80, height: 50 }), 8).body;
        model.extrude(model.sketch("YZ", { kind: "rectangle", corner: [-25, 8], width: 50, height: 37 }), 8, { body: base, operation: "Fuse" });
        for (const x of [-28, 28]) model.hole(base.face("bottom"), 7, { at: [x, 0, 0] });
    )")).ok);
    FeatureNode imported;
    imported.type = FeatureType::ImportedBody;
    imported.name = "Bracket";
    imported.importedBrep = std::make_shared<const std::string>(KernelAdapter::SerializeBrep(other.GetBodyShape("body_1").value).value);
    ASSERT_TRUE(session.AddFeature(imported).ok);

    const auto result = Run(R"(
        const old = model.body("Bracket");
        const [length, width, height] = old.size, low = old.box.min;
        const top = old.faces(f => f.kind === "plane" && f.normal[2] > 0.99).sort((a, b) => a.center[2] - b.center[2])[0];
        const thick = top.center[2] - low[2];
        const wall = old.face("top").box;
        model.setParameters({ length: length, width: width, height: height, thick: thick });
        const base = model.extrude(model.sketch("XY", { kind: "rectangle", center: [0, 0], width: "length", height: "width" }), "thick").body;
        model.extrude(model.sketch("YZ", { kind: "rectangle", corner: [low[1], thick], width: "width", height: "height - thick" }),
            wall.size[0], { body: base, operation: "Fuse" });
        print(model.compare(old, base).extra.regions);
        const holes = old.faces(f => f.kind === "cylinder");
        for (const h of holes) model.hole(base.face("bottom"), 2 * h.radius, { at: [h.axis.origin[0], h.axis.origin[1], low[2]] });
        const last = model.compare(old, base);
        print(last.match, last.missing.regions, last.extra.regions);
    )");
    ASSERT_TRUE(result.ok) << result.error.toStdString() << " in line " << result.line;
    EXPECT_EQ(output, (QStringList{"2", "1 0 0"}));
    EXPECT_NEAR(Volume("body_2"), other.GetBodyVolume("body_1").value, 1e-3);
    ASSERT_TRUE(session.SetGlobalParameter("length", "100").ok);
    EXPECT_GT(Volume("body_2"), Volume("body_1"));
}

TEST_F(ScriptTest, ChangesWhatIsThere) {
    ASSERT_TRUE(Run(R"(model.box(10, 10, 10, { name: "Block" });)").ok);
    const auto result = Run(R"(
        const block = model.feature("Block");
        block.set({ dz: 2 * block.fields.dz });
        const lid = model.sketch(model.body("Block").face("top"), { kind: "circle", center: [0, 0], diameter: 4 });
        model.extrude(lid, 3, { body: "Block", operation: "Fuse" });
        print(model.features().length, model.parameters().length);
    )");
    ASSERT_TRUE(result.ok) << result.error.toStdString() << " in line " << result.line;
    EXPECT_NEAR(Volume(), 2000.0 + 12.0 * std::numbers::pi, 1e-6);
    EXPECT_EQ(output, QStringList(QStringLiteral("3 0")));
}

TEST_F(ScriptTest, ErrorsNameTheLine) {
    auto result = Run("model.box(1, 1, 1);\n\nmodel.fillet('body_1/edge/0', -1);\n");
    EXPECT_FALSE(result.ok);
    EXPECT_EQ(result.line, 3) << result.error.toStdString();
    EXPECT_FALSE(result.error.isEmpty());

    result = Run("const a = 1;\nconst b = ;\n");
    EXPECT_FALSE(result.ok);
    EXPECT_EQ(result.line, 2) << result.error.toStdString();

    result = Run("function deep() {\n    nothing.at.all();\n}\ndeep();");
    EXPECT_FALSE(result.ok);
    EXPECT_EQ(result.line, 2) << result.error.toStdString();
    EXPECT_NE(result.error.indexOf(QStringLiteral("nothing")), -1);

    EXPECT_TRUE(Run("try { model.body('x'); } catch (e) { print(e.message); }").ok);
    ASSERT_EQ(output.size(), 1);
    EXPECT_NE(output[0].indexOf(QStringLiteral("'x'")), -1);
}

TEST_F(ScriptTest, ReachesNothingButTheDocument) {
    ASSERT_TRUE(Run(R"(print(typeof Qt, typeof require, typeof XMLHttpRequest, typeof host, typeof process);)").ok);
    EXPECT_EQ(output, QStringList(QStringLiteral("undefined undefined undefined undefined undefined")));
    EXPECT_FALSE(Run("import * as fs from 'file:///etc/passwd';").ok);
}

TEST_F(ScriptTest, AnEndlessScriptCanBeStopped) {
    ScriptResult result;
    std::thread thread([&]() { result = Run("print('go'); while (true) { }"); });
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    runner.Stop();
    thread.join();
    EXPECT_FALSE(result.ok);
    EXPECT_TRUE(result.stopped);
    EXPECT_TRUE(Run("print('again');").ok) << "the next one runs";
}

TEST_F(ScriptTest, FilesStayOutOfReach) {
    for (const char* type : {"Component", "Derive", "DerivedParameters", "ImportedBody"}) {
        const auto script = QStringLiteral("model.add({type: '%1', file: '/etc/passwd', componentFile: '/etc/passwd'})").arg(QLatin1String(type));
        EXPECT_FALSE(RunOn(session, script).ok) << type;
        EXPECT_FALSE(RunOn(session, QStringLiteral("model.add({type: '%1'})").arg(QLatin1String(type))).ok) << type;
    }
    EXPECT_TRUE(session.ListFeatures().empty());
}

TEST_F(ScriptTest, GetsAnswers) {
    ASSERT_TRUE(Run("model.box(20, 20, 20);").ok);
    const auto face = QString::fromStdString(session.ListFaces("body_1").back().id);
    const auto edge = QString::fromStdString(session.ListEdges("body_1").front().id);
    spark3d::services::scripting::ScriptOptions options;
    options.values = QStringLiteral(R"({"size": 5, "on": true, "top": {"face": "%1"}, "rims": [{"edge": "%2"}], "whole": {"body": "body_1"}, "none": null})").arg(face, edge);
    const auto run = [&](const char* script) {
        output.clear();
        return runner.Run(QString::fromUtf8(script), session, [this](const QString& text) { output << text; }, options);
    };
    const auto result = run(R"(
        print(values.size, values.on, values.top.kind, values.rims.length, values.rims[0].kind, values.whole.volume, values.none);
        model.hole(values.top, values.size);
        values.size = 7;
        print(values.size);
    )");
    ASSERT_TRUE(result.ok) << result.error.toStdString();
    EXPECT_EQ(output, (QStringList{QStringLiteral("5 true plane 1 line 8000 null"), QStringLiteral("5")}));
    EXPECT_EQ(session.ListFeatures().size(), 2u);
    options.values = QStringLiteral(R"({"top": {"face": "body_1/face/gone"}})");
    EXPECT_FALSE(run("print(1);").ok);
    ASSERT_TRUE(Run("print(typeof values);").ok);
    EXPECT_EQ(output, QStringList{QStringLiteral("undefined")});
}

TEST_F(ScriptTest, ForeignScriptsHaveLimits) {
    spark3d::services::scripting::ScriptOptions options;
    options.longest = std::chrono::milliseconds(300);
    options.mostFeatures = 3;
    const auto run = [&](const char* script) { return runner.Run(QString::fromUtf8(script), session, {}, options); };
    const auto endless = run("while (true) { }");
    EXPECT_FALSE(endless.ok);
    EXPECT_TRUE(endless.tookTooLong);
    options.longest = std::chrono::minutes(1);
    const auto many = run("for (let i = 0; i < 4; ++i) model.box(1, 1, 1);");
    EXPECT_NE(many.error.indexOf(QStringLiteral("more than 3 features")), -1) << many.error.toStdString();
    EXPECT_EQ(session.ListFeatures().size(), 3u);
}

TEST_F(ScriptTest, ThePartCanBeWrittenAsAScript) {
    const auto made = Run(R"(
        model.box(1, 1, 1).remove();
        model.setParameters({ width: 40, half: "width / 2" });
        const outline = model.sketch("XY", [{ kind: "rectangle", center: [0, 0], width: "width", height: "half" }], { name: "Outline" });
        const plate = model.extrude(outline, 8);
        const hole = model.hole(plate.body.face("top"), 5, { kind: "Counterbore", headDiameter: 9, headDepth: 3 });
        model.pattern({ references: [hole], body: plate.body, countX: 2, spacingX: 12, countY: 1, axis: "X" });
        const rim = plate.body.edges(e => e.kind === "circle" && e.center[2] > 7.9);
        model.chamfer(rim, 0.5);
        model.mirror({ body: plate.body, plane: "YZ" });
    )");
    ASSERT_TRUE(made.ok) << made.error.toStdString() << " in line " << made.line;
    const auto script = ModelApi(session).WriteScript();
    ASSERT_TRUE(script.ok) << script.error;

    DocumentSession other;
    other.SetSketchSolver(spark3d::sketch::SolveConstraints);
    const auto result = RunOn(other, QString::fromStdString(script.value));
    ASSERT_TRUE(result.ok) << result.error.toStdString() << " in line " << result.line << "\n" << script.value;
    ASSERT_EQ(other.ListFeatures().size(), session.ListFeatures().size());
    const auto body = other.ListBodies().at(0);
    EXPECT_NE(body.id, session.ListBodies().at(0).id) << "the IDs differ, so the script must not depend on them";
    EXPECT_NEAR(body.volume, session.ListBodies().at(0).volume, 1e-6);
    ASSERT_TRUE(other.SetGlobalParameter("width", "50").ok);
    ASSERT_TRUE(session.SetGlobalParameter("width", "50").ok);
    EXPECT_NEAR(other.ListBodies().at(0).volume, session.ListBodies().at(0).volume, 1e-6);
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    ::testing::InitGoogleTest(&argc, argv);
    return spark3d::kernel::EndProgram(RUN_ALL_TESTS());
}

TEST_F(ScriptTest, FindsPlacesOnFacesForSketches) {
    const auto result = Run(R"(
        const block = model.box(40, 30, 20, { origin: [7, -3, 5] }).body;
        for (const side of block.faces()) {
            const middle = side.inSketch(side.center);
            const post = model.extrude(model.sketch(side, { kind: "circle", center: middle, radius: 2 }), 10).body;
            const far = [0, 1, 2].map(i => post.box.min[i] / 2 + post.box.max[i] / 2 - side.center[i] - 5 * side.normal[i]);
            if (Math.hypot(...far) > 1e-6) throw new Error(side + " is off by " + far);
        }
        const round = model.cylinder(5, 5).body.faces(f => f.kind !== "plane")[0];
        try { round.inSketch([0, 0, 0]); print("no error"); } catch (problem) { print("refused"); }
    )");
    ASSERT_TRUE(result.ok) << result.error.toStdString() << " in line " << result.line;
    EXPECT_EQ(output, QStringList{QStringLiteral("refused")});
}
