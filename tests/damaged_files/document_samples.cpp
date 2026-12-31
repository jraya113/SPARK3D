// Samples of SPARK3D's own files and of tables, circuits, rockets and airfoils
#include "../cadir_part.hpp"
#include "../device_program.hpp"
#include "../kicad_test_board.hpp"
#include "../openrocket_test_design.hpp"
#include "file_readers.hpp"
#include "sample_files.hpp"

#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/file_contents.hpp"
#include "spark3d/document/parameter_sheet.hpp"
#include "spark3d/document/presentation_file.hpp"
#include "spark3d/document/sheet_file.hpp"
#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/electronics/circuit.hpp"
#include "spark3d/generators/harness_plan.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/machining/job.hpp"
#include "spark3d/mbd/annotations.hpp"
#include "spark3d/mbd/stack_up.hpp"
#include "spark3d/package/revisions.hpp"
#include "spark3d/package/safe_file.hpp"
#include "spark3d/package/writer.hpp"
#include "spark3d/simulation/study.hpp"

#include <cmath>
#include <cstdint>
#include <memory>
#include <numbers>
#include <stdexcept>
#include <string>
#include <utility>

namespace spark3d::tests::samples {

namespace {

namespace param = document::param;
using document::FeatureNode;
using document::FeatureType;

/// The value, or an exception that says why there is none
template <class T>
T Good(kernel::Result<T> result) {
    if (!result) {
        throw std::runtime_error("A sample could not be made: " + result.error);
    }
    return std::move(result.value);
}

/// Two bodies: a box with a rounded edge, and an imported shape
document::DocumentState Part() {
    document::DocumentSession session;
    FeatureNode box;
    box.type = FeatureType::Box;
    box.name = "Box";
    box.parameters = {{param::kDx, 20.0}, {param::kDy, 10.0}, {param::kDz, 5.0}};
    static_cast<void>(session.AddFeature(box));
    FeatureNode import;
    import.type = FeatureType::ImportedBody;
    import.name = "Import";
    import.importedBrep = std::make_shared<const std::string>(
        Good(kernel::KernelAdapter::SerializeBrep(Good(kernel::KernelAdapter::MakeCylinder(3.0, 9.0)))));
    static_cast<void>(session.AddFeature(import));
    auto state = session.ExportState();
    if (state.features.size() != 2) {
        throw std::runtime_error("The sample part has the wrong number of features");
    }
    state.properties["material"] = "Steel";
    return state;
}

drawing::Drawing FullDrawing() {
    auto drawing = drawing::NewDrawing();
    drawing.titleBlock.number = "SP-001";
    auto& sheet = drawing.sheets[0];
    drawing::View view;
    view.scale = 2.0;
    const int id = drawing::AddView(drawing, sheet, view);
    drawing::View plan;
    plan.building = drawing::BuildingView{};
    plan.building->level = "LVL_1";
    plan.frame = drawing::FrameOf(*plan.building);
    drawing::AddView(drawing, sheet, plan);
    drawing::Note note;
    note.view = id;
    note.tip = kernel::Vec2{60.0, 10.0};
    note.at = {80.0, 90.0};
    note.text = "Break sharp edges\n0.5 \u00d7 45\u00b0";
    drawing::AddNote(drawing, sheet, note);
    for (const auto kind : {drawing::TableKind::Parts, drawing::TableKind::Revisions}) {
        drawing::AddTable(drawing, sheet, {0, kind, drawing::TablePlace(sheet, kind), 0, {}, {{"A", "First", "2026-01-01"}}});
    }
    drawing::AddSheet(drawing);
    return drawing;
}

/// A program in the ELF format that many compilers write
std::string Elf(const std::string& content) {
    std::string out(52 + 32, '\0');
    out.replace(0, 6, "\x7F"
                      "ELF\x01\x01");
    const auto put = [&out](std::size_t at, std::uint32_t value) {
        for (std::size_t i = 0; i < 4; ++i) {
            out[at + i] = static_cast<char>(value >> (8 * i) & 0xFF);
        }
    };
    out[18] = 83; // An AVR chip
    put(28, 52);
    out[42] = 32;
    out[44] = 1;
    put(52, 1);
    put(56, 84);
    put(68, static_cast<std::uint32_t>(content.size()));
    return out + content;
}

} // namespace

Files Document(const Folder& folder) {
    static_cast<void>(Good(document::SaveDocument(Part(), folder / "good.SPARK")));
    return {ReadBytes(folder / "good.SPARK")};
}

/// An assembly that keeps a copy of its part, and the same one with the part itself in the file, after a release
Files OneFile(const Folder& folder) {
    static_cast<void>(Good(document::SaveDocument(Part(), folder / "part.SPARK")));
    document::ComponentLibrary library;
    FeatureNode placed;
    placed.type = FeatureType::Component;
    placed.componentFile = document::ComponentFileName(folder / "part.SPARK");
    placed.component = library.Load(placed);
    document::DocumentSession session;
    static_cast<void>(session.AddFeature(placed));
    const auto file = folder / "good.SPARK";
    static_cast<void>(Good(document::SaveDocument(session.ExportState(), file, document::LinkedCopies::Keep)));
    Files out{ReadBytes(file)};
    if (Good(document::PackLinks(document::ComponentFileName(file))).places.empty() || !package::Release(file).empty()) {
        throw std::runtime_error("The sample file could not take its part");
    }
    out.push_back(ReadBytes(file));
    return out;
}

Files DocumentText(const Folder&) {
    return {Good(document::SerializeDocument(Part()))};
}

Files SheetFile(const Folder& folder) {
    const document::SheetFile sheets{{{0, document::ComponentFileName(folder / "frame.SPARK")}}, {{"lengthUnit", "in"}}, {{"drawing", "text"}}};
    static_cast<void>(Good(document::SaveSheetFile(sheets, folder / "good.SPARK")));
    return {ReadBytes(folder / "good.SPARK")};
}

/// Of the program Instructor
Files Instruction(const Folder& folder) {
    const auto file = folder / "good.winst";
    package::Writer writer;
    const std::string project = R"({"model":{"file":"Pump.SPARK","source":{"path":"../Pump/Pump.SPARK","sha256":"00ff"}},"steps":[{"text":"Oil it"}]})";
    if (!writer.Add(package::Pack({"project.json", project, 0}).value()) || !writer.Add(package::Pack({"media/one.png", "picture", 0}).value()) ||
        !package::WriteSafely(file, std::move(writer).Finish()).empty()) {
        throw std::runtime_error("The sample instruction could not be written");
    }
    return {ReadBytes(file)};
}

Files Presentation(const Folder&) {
    document::PresentationViews views;
    document::PresentationView view;
    view.name = "Apart";
    view.spacing = 150.0;
    view.moved["body_2"] = {1.0, -2.5, 3.0};
    view.hidden = {"body_1"};
    view.camera = document::PresentationCamera{{1, 2, 3}, {4, 5, 6}, {0, 1, 0}, 42.0, 25.0, true};
    view.animation.actions = {{document::AnimationAction::Kind::ExplodeView, {}, 100.0, 0.0, 0.0, 4.0, true}};
    views.Add(view);
    return {document::SerializeViews(views)};
}

Files DrawingText(const Folder&) {
    return {drawing::Serialize(FullDrawing())};
}

Files Annotations(const Folder&) {
    mbd::AnnotationSet set;
    mbd::Annotation size;
    size.id = set.nextId++;
    size.on = {{"body_1", "body_1/face/1", false}, {"body_1", "body_1/face/2", false}};
    size.content = mbd::Size{};
    mbd::Annotation note = size;
    note.id = set.nextId++;
    note.content = mbd::Note{"Paint \"red\""};
    mbd::Annotation sign = size;
    sign.id = set.nextId++;
    sign.content = drawing::Sign{};
    set.items = {size, note, sign};
    return {mbd::Serialize(set)};
}

Files StackUps(const Folder&) {
    mbd::StackUpSet all;
    mbd::StackUp item;
    item.id = all.nextId++;
    item.name = "Gap \"A\"";
    item.from = {"body_1", "body_1/face/1", false};
    item.to = {"body_2", "body_2/edge/1", true};
    item.lowest = 0.1;
    item.tried = {{"annotation:3", 0.02}};
    all.items = {item};
    return {mbd::Serialize(all)};
}

Files Studies(const Folder&) {
    simulation::Study study;
    study.id = 1;
    study.name = "Bracket";
    study.bodyId = "body_1";
    simulation::Support support;
    support.id = 2;
    support.faceIds = {"face-1", "face-2"};
    study.supports.push_back(support);
    simulation::Load load;
    load.id = 3;
    load.faceIds = {"face-5"};
    load.magnitude = 1.0e6;
    study.loads.push_back(load);
    study.localSizes.push_back({4, {"face-1"}, 0.4});
    study.printing.on = true;
    study.printing.denser = simulation::EmptyPlan({{0.0, 0.0, 0.0}, {30.0, 20.0, 10.0}}, 0.15, 1.0);
    simulation::StudyBook book;
    book.studies.push_back(study);
    book.active = 1;
    book.nextId = 5;
    return {simulation::Serialize(book)};
}

Files Harness(const Folder&) {
    generators::HarnessPlan plan;
    plan.connectors = {{"J1", 0, generators::ConnectorKind::TwoRows, "", {"1", "2", "GND"}}, {"J2", 1, generators::ConnectorKind::OneRow, "ABC-2", {"1", "2"}}};
    plan.wires = {{"W1", 0, "1", 1, "2", 0.75, "red", "+12V"}, {"W2", 0, "GND", 1, "1", 0.75, "black", "GND"}};
    return {document::SerializeHarness(plan)};
}

Files Table(const Folder&) {
    return {"Name,Value,Unit\nWidth,12.5,mm\n\"Height\",\"Width * 2\"\n\nAngle,30,deg\n", "sep=;\nName;Value;Unit\nWidth;12,5;mm\n"};
}

Files ExcelTable(const Folder& folder) {
    const std::vector<document::GlobalParameter> parameters{{"Width", "12.5", 12.5, true, {}}, {"Height", "Width * 2", 25.0, true, {}}};
    static_cast<void>(Good(document::WriteParameterSheet(parameters, folder / "good.xlsx")));
    return {ReadBytes(folder / "good.xlsx")};
}

Files KicadBoard(const Folder&) {
    return {TestBoard()};
}

Files CircuitSetup(const Folder&) {
    electronics::CircuitSetup setup;
    setup.ground = "GND";
    setup.supplies = {{"+12V", 12.0}};
    return {electronics::Serialize(setup)};
}

Files Machining(const Folder&) {
    machining::MachiningPlan plan;
    plan.mill = {machining::StarterSetup("body-1")};
    plan.flat.emplace_back().items = {{"body-2", 3, true}};
    return {machining::ToJson(plan)};
}

Files ChipProgram(const Folder&) {
    return {std::string(kDeviceProgram), Elf("\x01\x02\x03\x04\x05\x06\x07\x08")};
}

Files DesignHistory(const Folder&) {
    CadirPart part;
    const auto outline = part.Sketch(0);
    part.Rectangle(outline, 0, 0, 60, 40);
    part.Extrude("Base", outline, "new_body", {{"kind", "blind"}, {"length", 10.0}});
    const auto center = part.Sketch(10);
    part.Point(center, 30, 20);
    part.Hole("Bore", center, 8.0, {{"kind", "through_all"}});
    part.Fillet("Corner", 5.0, CadirPart::Json::array({CadirPart::PickEdge(CadirPart::Xyz(60, 40, 0), CadirPart::Xyz(60, 40, 10))}));
    return {part.Text()};
}

Files OpenRocket(const Folder&) {
    const std::string design(test::kOpenRocketDesign);
    return {design, test::ZipOf("rocket.ork", design, 0, design.size())};
}

Files RaspMotors(const Folder&) {
    return {"; a comment\r\nX10 18 70 3-5-P 0.011 0.024 Test Maker\r\n  0.1 5\r\n  0.2 12.0\r\n0.4 5\r\n1.6 0\r\n;\r\n"
            "Y20 24 95 0 0.02 0.05 Other\n0.5 20\n1.0 0\n"};
}

Files RockSimMotors(const Folder&) {
    return {"<?xml version='1.0'?><!-- <engine code='no'/> --><engine-database><engine-list>\n"
            "<engine mfg=\"A &amp; B\" code=\"Z7\" dia=\"18.\" len=\"70.\" propWt=\"11.\" initWt=\"24\" delays=\"4,6\">\n"
            "<comments>text</comments><data>\n<eng-data t=\"0.\" f=\"0.\" m=\"11.\" cg=\"35.\"/>\n"
            "<eng-data f=\"5.\" t=\"0.1\" m=\"9.\" cg=\"35.\"/><eng-data t=\"1.1\" f=\"0.\"/>\n</data></engine></engine-list></engine-database>"};
}

Files Airfoil(const Folder&) {
    std::string text = "Oval\n";
    for (int i = 0; i <= 24; ++i) {
        const double angle = 2.0 * std::numbers::pi * i / 24.0;
        text += std::to_string(0.5 + 0.5 * std::cos(angle)) + " " + std::to_string(0.06 * std::sin(angle)) + "\n";
    }
    return {text};
}

} // namespace spark3d::tests::samples
