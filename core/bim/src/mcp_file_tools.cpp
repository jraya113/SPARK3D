#include "mcp_tools.hpp"
#include "spark3d/bim/analysis_adapters.hpp"
#include "spark3d/bim/dxf_exporter.hpp"
#include "spark3d/bim/engineering_checks.hpp"
#include "spark3d/bim/export_formats.hpp"
#include "spark3d/bim/gltf_exporter.hpp"
#include "spark3d/bim/mesh_reports.hpp"
#include "spark3d/bim/plain_text.hpp"
#include "spark3d/bim/project_report.hpp"
#include "spark3d/bim/project_sidecar.hpp"
#include "spark3d/bim/sheet_composer.hpp"
#include "spark3d/bim/worksets.hpp"

#include <string>

// Tools that write files.
namespace spark3d::bim::mcp {

namespace {

std::string ExportDxf(const ToolCall& call) {
    const auto& doc = call.session.Document();
    const std::string lvl = call.args.value("level_id", "LVL_1");
    const std::string outPath = call.args.value("output_path", "plan.dxf");
    const auto dxf = DxfExporter::ExportFloorPlanDxf(doc, lvl);
    if (!dxf.ok) return MakeToolResult(call.id, dxf.error, true).dump();
    const auto wr = DxfExporter::WriteDxfFile(dxf.value, outPath);
    if (!wr.ok) return MakeToolResult(call.id, wr.error, true).dump();
    return MakeToolResult(call.id, "Exported DXF R12 to " + outPath).dump();
}

std::string ExportBcfXml(const ToolCall& call) {
    const auto& doc = call.session.Document();
    const std::string outPath = call.args.value("output_path", "clashes.bcf.xml");
    const auto topics = doc.BuildBcfTopicsFromClashes(doc.DetectClashes(true, 0.0));
    const auto wr = IfcDocument::ExportBcf21Xml(topics, outPath);
    if (!wr.ok) return MakeToolResult(call.id, wr.error, true).dump();
    return MakeToolResult(call.id, "Exported " + std::to_string(topics.size()) + " BCF 2.1 topics to " + outPath).dump();
}

std::string SaveProject(const ToolCall& call) {
    const auto& doc = call.session.Document();
    const std::string outPath = call.args.value("output_path", "project.sparkbim.json");
    BimWorksetManager wm;
    const auto sc = ProjectSidecarIO::Capture(doc, wm);
    const auto wr = ProjectSidecarIO::SaveToFile(sc, outPath);
    if (!wr.ok) return MakeToolResult(call.id, wr.error, true).dump();
    return MakeToolResult(call.id, "Saved project sidecar to " + outPath).dump();
}

std::string ExportCoverSheetSvg(const ToolCall& call) {
    const auto& doc = call.session.Document();
    const std::string outPath = call.args.value("output_path", "sheet_g001.svg");
    const auto svg = SheetComposer::ComposeCoverSheetSvg(doc);
    if (!svg.ok) return MakeToolResult(call.id, svg.error, true).dump();
    const auto wr = SheetComposer::WriteSheetSvg(svg.value, outPath);
    if (!wr.ok) return MakeToolResult(call.id, wr.error, true).dump();
    return MakeToolResult(call.id, "Exported G001 Cover Sheet to " + outPath).dump();
}

std::string ExportGltf(const ToolCall& call) {
    const std::string outPath = call.args.value("output_path", "model.gltf");
    const auto g = GltfExporter::ExportSceneGltfJson(call.session.BuildRenderScene());
    if (!g.ok) return MakeToolResult(call.id, g.error, true).dump();
    const auto wr = GltfExporter::WriteGltfFile(g.value, outPath);
    if (!wr.ok) return MakeToolResult(call.id, wr.error, true).dump();
    return MakeToolResult(call.id, "Exported glTF 2.0 to " + outPath).dump();
}

std::string ExportCobieCsv(const ToolCall& call) {
    const auto& doc = call.session.Document();
    const std::filesystem::path dir(call.args.value("output_dir", "."));
    (void)BimEngineeringTools::WriteCsvFile(BimExportFormats::ExportCobieSpacesCsv(doc), dir / "cobie_spaces.csv");
    (void)BimEngineeringTools::WriteCsvFile(BimExportFormats::ExportCobieComponentsCsv(doc), dir / "cobie_components.csv");
    return MakeToolResult(call.id, "Exported COBie CSVs to " + PathText(dir)).dump();
}

std::string ExportStl(const ToolCall& call) {
    const std::string p = call.args.value("output_path", "model.stl");
    const auto wr = BimExportFormats::WriteBinaryFile(BimExportFormats::ExportSceneBinaryStl(call.session.BuildRenderScene()), p);
    if (!wr.ok) return MakeToolResult(call.id, wr.error, true).dump();
    return MakeToolResult(call.id, "Exported binary STL to " + p).dump();
}

std::string ExportGeojson(const ToolCall& call) {
    const auto& doc = call.session.Document();
    const std::string p = call.args.value("output_path", "footprint.geojson");
    const auto wr = BuildingAnalysisAdapters::WriteTextFile(BimExportFormats::ExportFootprintGeoJson(doc), p);
    if (!wr.ok) return MakeToolResult(call.id, wr.error, true).dump();
    return MakeToolResult(call.id, "Exported GeoJSON to " + p).dump();
}

std::string ExportMarkdownReport(const ToolCall& call) {
    const auto& doc = call.session.Document();
    const std::string p = call.args.value("output_path", "report.md");
    const auto wr = BuildingAnalysisAdapters::WriteTextFile(BimMeshReports::GenerateMarkdownReport(doc), p);
    if (!wr.ok) return MakeToolResult(call.id, wr.error, true).dump();
    return MakeToolResult(call.id, "Exported Markdown report to " + p).dump();
}

std::string ExportJsonl(const ToolCall& call) {
    const auto& doc = call.session.Document();
    const std::string p = call.args.value("output_path", "elements.jsonl");
    const auto wr = BuildingAnalysisAdapters::WriteTextFile(BimMeshReports::ExportElementsJsonl(doc), p);
    if (!wr.ok) return MakeToolResult(call.id, wr.error, true).dump();
    return MakeToolResult(call.id, "Exported JSONL stream to " + p).dump();
}

std::string ExportAsciiStl(const ToolCall& call) {
    const std::string p = call.args.value("output_path", "model_ascii.stl");
    const auto wr = BuildingAnalysisAdapters::WriteTextFile(BimMeshReports::ExportSceneAsciiStl(call.session.BuildRenderScene()), p);
    if (!wr.ok) return MakeToolResult(call.id, wr.error, true).dump();
    return MakeToolResult(call.id, "Exported ASCII STL to " + p).dump();
}

std::string ExportIfc(const ToolCall& call) {
    const std::string path = call.args.value("output_path", "");
    const auto res = call.session.Document().ExportIfc4(path);
    if (!res.ok) return MakeToolResult(call.id, res.error, true).dump();
    return MakeToolResult(call.id, "Exported IFC4 to " + path).dump();
}

std::string ExportSheetSvg(const ToolCall& call) {
    const auto& doc = call.session.Document();
    const std::string sname = call.args.value("sheet", "A101");
    const std::string path = call.args.value("output_path", "");
    if (sname == "P101") {
        const auto psvg = SheetComposer::ComposeScheduleSheetSvg(doc);
        if (!psvg.ok) return MakeToolResult(call.id, psvg.error, true).dump();
        const auto pw = SheetComposer::WriteSheetSvg(psvg.value, path);
        if (!pw.ok) return MakeToolResult(call.id, pw.error, true).dump();
        return MakeToolResult(call.id, "Exported sheet P101 to " + path).dump();
    }
    DrawingSheet sheet = SheetComposer::BuildDefaultA101Sheet(doc);
    if (sname == "A201")
        sheet = SheetComposer::BuildDefaultA201Sheet(doc);
    else if (sname == "S101")
        sheet = SheetComposer::BuildDefaultS101Sheet(doc);
    else if (sname == "M101")
        sheet = SheetComposer::BuildDefaultM101Sheet(doc);
    const auto svg = SheetComposer::ComposeSheetSvg(doc, sheet);
    if (!svg.ok) return MakeToolResult(call.id, svg.error, true).dump();
    const auto w = SheetComposer::WriteSheetSvg(svg.value, path);
    if (!w.ok) return MakeToolResult(call.id, w.error, true).dump();
    return MakeToolResult(call.id, "Exported sheet " + sname + " to " + path).dump();
}

std::string ExportHtmlReport(const ToolCall& call) {
    const auto& doc = call.session.Document();
    const std::string path = call.args.value("output_path", "");
    const auto w = BimProjectReport::WriteHtmlFile(BimProjectReport::GenerateHtmlReport(doc), path);
    if (!w.ok) return MakeToolResult(call.id, w.error, true).dump();
    return MakeToolResult(call.id, "Exported HTML report to " + path).dump();
}

} // namespace

const ToolTable& FileTools() {
    static const ToolTable tools{
        {"bim_export_dxf", &ExportDxf},
        {"bim_export_bcf_xml", &ExportBcfXml},
        {"bim_save_project", &SaveProject},
        {"bim_export_cover_sheet_svg", &ExportCoverSheetSvg},
        {"bim_export_gltf", &ExportGltf},
        {"bim_export_cobie_csv", &ExportCobieCsv},
        {"bim_export_stl", &ExportStl},
        {"bim_export_geojson", &ExportGeojson},
        {"bim_export_markdown_report", &ExportMarkdownReport},
        {"bim_export_jsonl", &ExportJsonl},
        {"bim_export_ascii_stl", &ExportAsciiStl},
        {"bim_export_ifc", &ExportIfc},
        {"bim_export_sheet_svg", &ExportSheetSvg},
        {"bim_export_html_report", &ExportHtmlReport},
    };
    return tools;
}

} // namespace spark3d::bim::mcp
