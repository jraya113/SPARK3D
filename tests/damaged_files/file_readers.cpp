#include "file_readers.hpp"

#include "sample_files.hpp"

#include "spark3d/aircraft/airfoil.hpp"
#include "spark3d/bim/ifc_document.hpp"
#include "spark3d/bim/scene_model.hpp"
#include "spark3d/bim_engines/issue_files.hpp"
#include "spark3d/bim_engines/requirements.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/file_contents.hpp"
#include "spark3d/document/openrocket_import.hpp"
#include "spark3d/document/parameter_sheet.hpp"
#include "spark3d/document/presentation_file.hpp"
#include "spark3d/document/sheet_file.hpp"
#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/drawing/template.hpp"
#include "spark3d/electronics/circuit.hpp"
#include "spark3d/electronics/kicad.hpp"
#include "spark3d/generators/harness_plan.hpp"
#include "spark3d/io/file_formats.hpp"
#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/io/point_cloud.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/machining/job.hpp"
#include "spark3d/mbd/annotations.hpp"
#include "spark3d/mbd/stack_up.hpp"
#include "spark3d/package/documents.hpp"
#include "spark3d/package/instruction_link.hpp"
#include "spark3d/package/revisions.hpp"
#include "spark3d/recognition/design_history.hpp"
#include "spark3d/rocketry/motor.hpp"
#include "spark3d/simulation/study.hpp"

#include <fstream>
#include <iterator>
#include <stdexcept>

namespace spark3d::tests {

namespace {

namespace fs = std::filesystem;
using Read = std::function<bool(const std::string&, const fs::path&)>;

/// A reader that takes a file
template <class Reader>
Read FromFile(Reader reader) {
    return [reader](const std::string&, const fs::path& file) { return static_cast<bool>(reader(file)); };
}

/// A reader that takes the content of a file
template <class Reader>
Read FromText(Reader reader) {
    return [reader](const std::string& bytes, const fs::path&) { return static_cast<bool>(reader(bytes)); };
}

/// Opening a document also builds its features again.
bool OpenDocument(const kernel::Result<document::DocumentState>& state) {
    document::DocumentSession session;
    return state && session.LoadState(state.value).ok;
}

/// Every part and assembly in it, and what else goes through the whole file
bool ReadOneFile(const fs::path& file) {
    const auto contents = document::ListContents(document::ComponentFileName(file));
    static_cast<void>(package::RevisionsIn(file));
    bool isGood = static_cast<bool>(contents);
    for (const auto& each : contents.value) {
        document::ComponentLibrary library;
        document::DocumentSession session;
        const auto state = document::LoadDocument(document::ComponentPath(each.file), &library);
        isGood = state && session.LoadState(state.value).ok && isGood;
    }
    const bool isReleased = package::Release(file).empty();
    return isReleased && isGood;
}

/// The way of saving: a document comes in anew, and the others stay or nothing is written.
bool SaveBesideOthers(const fs::path& file) {
    std::string problem;
    const auto container = package::Container::Load(file, problem);
    bool isGood = container.has_value();
    for (const auto& document : isGood ? container->Documents() : std::vector<package::DocumentInFile>()) {
        for (const auto& entry : container->EntriesOf(document.inside)) {
            isGood = container->Read(document.inside, entry).has_value() && isGood;
        }
    }
    const auto before = package::DocumentsIn(file).size();
    const bool isSaved = package::SaveAt(file, package::Kind::Assembly, {{std::string(package::kDocumentEntry), R"({"features":[]})", 3}}).empty();
    if (package::DocumentsIn(file).size() < before) {
        throw std::logic_error("Saving lost a document");
    }
    return isSaved && isGood;
}

bool ReadTable(const fs::path& file) {
    const bool hasParameters = document::ReadParameterSheet(file).ok;
    static_cast<void>(document::ReadPointSheet(file));
    return hasParameters;
}

bool ReadInstruction(const fs::path& file) {
    const bool hasLink = package::InstructionLinkIn(file).has_value();
    return package::ChangeInstructionLink(file, [](const std::string&) { return std::string("Other.SPARK"); }).empty() && hasLink;
}

std::vector<FileReader> MakeReaders() {
    const auto house = bim::BimViewerSession::BuildGableHouseTemplate();
    const auto mesh = FromFile([](const fs::path& f) { return io::ReadMeshFile(f); });
    const auto exact = FromFile([](const fs::path& f) { return io::ReadExactFile(f); });
    const auto points = FromFile([](const fs::path& f) { return io::ReadPointCloud(f); });
    std::vector<FileReader> readers{
        {"step", ".step", samples::Step, exact, true},
        {"iges", ".igs", samples::Iges, exact, true, true},
        {"brep", ".brep", samples::Brep, exact, true},
        {"stl", ".stl", samples::Stl, mesh},
        {"obj", ".obj", samples::Obj, mesh},
        {"ply", ".ply", samples::Ply, mesh},
        {"gltf", ".gltf", samples::Gltf, mesh},
        {"glb", ".glb", samples::Glb, mesh},
        {"threemf", ".3mf", samples::ThreeMf, mesh},
        {"svg", ".svg", samples::Svg, FromFile([](const fs::path& f) { return io::IoPipeline::ImportSvg(f); })},
        {"dxf", ".dxf", samples::Dxf, FromFile([](const fs::path& f) { return io::IoPipeline::ImportDxf(f); })},
        {"dxf_notes", ".dxf", samples::Dxf, FromFile([](const fs::path& f) { return io::IoPipeline::ImportDxf(f, io::DrawingNotes::Read); })},
        {"title_block", ".dxf", samples::Dxf, FromFile([](const fs::path& f) { return drawing::ReadTitleBlockDxf(f); })},
        {"pdf", ".pdf", samples::Pdf, FromFile([](const fs::path& f) { return io::IoPipeline::ImportPdf(f); })},
        {"points_xyz", ".xyz", samples::Xyz, points},
        {"points_pts", ".pts", samples::Pts, points},
        {"points_ptx", ".ptx", samples::Ptx, points},
        {"points_las", ".las", samples::Las, points},
        {"points_ply", ".ply", samples::PlyPoints, points},
        {"document", ".SPARK", samples::Document,
         [](const std::string&, const fs::path& file) { return OpenDocument(document::LoadDocument(file)); }, true},
        {"one_file", ".SPARK", samples::OneFile, FromFile(ReadOneFile), true},
        {"save_beside", ".SPARK", samples::OneFile, FromFile(SaveBesideOthers), true},
        {"document_text", ".json", samples::DocumentText,
         [](const std::string& text, const fs::path&) { return OpenDocument(document::ParseDocument(text)); }, true},
        {"sheet_file", ".SPARK", samples::SheetFile, FromFile([](const fs::path& f) { return document::LoadSheetFile(f); })},
        {"instruction", ".winst", samples::Instruction, FromFile(ReadInstruction)},
        {"presentation", ".json", samples::Presentation, FromText([](const std::string& t) { return document::ParseViews(t); })},
        {"drawing", ".json", samples::DrawingText, FromText([](const std::string& t) { return drawing::Parse(t); })},
        {"annotations", ".json", samples::Annotations, FromText([](const std::string& t) { return mbd::Parse(t); })},
        {"stack_ups", ".json", samples::StackUps, FromText([](const std::string& t) { return mbd::ParseStackUps(t); })},
        {"studies", ".json", samples::Studies, FromText([](const std::string& t) { return simulation::Parse(t); })},
        {"harness", ".json", samples::Harness, FromText([](const std::string& t) { return document::ParseHarness(t); })},
        {"table", ".csv", samples::Table, FromFile(ReadTable)},
        {"kicad", ".kicad_pcb", samples::KicadBoard, FromFile([](const fs::path& f) { return electronics::ReadKicadBoard(f); })},
        {"circuit", ".json", samples::CircuitSetup, FromText([](const std::string& t) { return electronics::ParseCircuitSetup(t); })},
        {"machining", ".json", samples::Machining, FromText([](const std::string& t) { return machining::PlanFromJson(t); })},
        {"chip_program", ".hex", samples::ChipProgram,
         FromText([](const std::string& t) { return electronics::ReadProgramFile(t, "atmega328p"); })},
        {"design_history", ".json", samples::DesignHistory, FromText([](const std::string& t) {
             return recognition::RebuildHistory(t, kernel::KernelAdapter::MakeBox(60, 40, 10).value);
         }), true},
        {"openrocket", ".ork", samples::OpenRocket, FromText([](const std::string& t) { return document::ImportOpenRocket(t, {}); })},
        {"motors_eng", ".eng", samples::RaspMotors, FromText([](const std::string& t) { return !rocketry::ReadRaspMotors(t).motors.empty(); })},
        {"motors_rse", ".rse", samples::RockSimMotors, FromText([](const std::string& t) { return !rocketry::ReadRockSimMotors(t).motors.empty(); })},
        {"airfoil", ".dat", samples::Airfoil, FromText([](const std::string& t) { return aircraft::ReadAirfoil(t); })},
        {"building", ".ifc", samples::Building, FromText([](const std::string& t) { return bim::IfcDocument::ParseIfc4(t); })},
        {"requirements", ".ids", samples::Requirements, FromText([house](const std::string& t) { return bim_engines::CheckRequirements(house, t); })},
        {"issues", ".bcf", samples::Issues, FromFile([house](const fs::path& f) { return bim_engines::OpenIssues(f, house); })},
    };
    if (document::CanUseExcelFiles()) {
        readers.push_back({"excel_table", ".xlsx", samples::ExcelTable, FromFile(ReadTable)});
    }
    return readers;
}

} // namespace

std::span<const FileReader> FileReaders() {
    static const std::vector<FileReader> kReaders = MakeReaders();
    return kReaders;
}

void WriteBytes(const fs::path& file, std::string_view bytes) {
    std::ofstream(file, std::ios::binary | std::ios::trunc) << bytes;
}

std::string ReadBytes(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

} // namespace spark3d::tests
