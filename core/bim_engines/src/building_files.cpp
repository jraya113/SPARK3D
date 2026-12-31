#include "spark3d/bim/plain_text.hpp"
#include "spark3d/bim_engines/building_files.hpp"

#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/dxf_exporter.hpp"
#include "spark3d/bim/export_formats.hpp"
#include "spark3d/bim/gbxml_writer.hpp"
#include "spark3d/bim/gltf_exporter.hpp"
#include "spark3d/bim/project_report.hpp"
#include "spark3d/bim/scene_model.hpp"
#include "spark3d/bim/sheet_composer.hpp"
#include "spark3d/bim/shared_building.hpp"
#include "spark3d/bim_engines/bim_engines.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/package/file_names.hpp"
#include "exact_shapes.hpp"

#include <algorithm>
#include <cctype>

namespace spark3d::bim_engines {

namespace {

using bim::Result;
using Path = std::filesystem::path;

std::string ExtensionOf(const Path& file) {
    std::string out = bim::PathText(file.extension());
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

bim::RenderScene SceneOf(const bim::IfcDocument& building) {
    bim::BimViewerSession session(building);
    session.SetHighlightClashes(false); // The colors of the parts, and not red ones
    return session.BuildRenderScene();
}

Result<bool> SavePlan(const bim::IfcDocument& building, const Path& file) {
    const auto& levels = building.Levels();
    if (levels.empty()) {
        return Result<bool>::Failure("The building has no level to draw.");
    }
    const auto lowest =
        std::min_element(levels.begin(), levels.end(), [](const auto& a, const auto& b) { return a.elevationMeters < b.elevationMeters; });
    const auto plan = bim::DxfExporter::ExportFloorPlanDxf(building, lowest->globalId);
    return plan ? bim::DxfExporter::WriteDxfFile(plan.value, file) : Result<bool>::Failure(plan.error);
}

Result<bool> SaveSheets(const bim::IfcDocument& building, const Path& file) {
    std::vector<std::string> numbers;
    for (const auto& sheet : bim::SheetComposer::AllSheets()) {
        numbers.push_back(sheet.number);
    }
    return MakeCadBridge()->ExportRichPdf(building, numbers, file);
}

} // namespace

const std::vector<BuildingFormat>& BuildingFormats() {
    static const std::vector<BuildingFormat> formats{
        {".ifc", "Building (IFC4)"},  {".pdf", "All sheets (PDF)"},   {".dxf", "Floor plan (DXF)"}, {".step", "Exact 3D model (STEP)"}, {".gltf", "3D model (glTF)"},
        {".obj", "3D model (OBJ)"},   {".stl", "3D model (STL)"},     {".html", "Report (HTML)"},     {".xml", "Rooms for energy programs (gbXML)"},
    };
    return formats;
}

Result<bool> SaveBuilding(const bim::IfcDocument& building, const Path& file) {
    const std::string extension = ExtensionOf(file);
    if (extension == ".ifc") {
        return bim::WithoutTeam(building, true).ExportIfc4(file); // Who works on what is not for other programs.
    }
    if (extension == ".pdf") {
        return SaveSheets(building, file);
    }
    if (extension == ".dxf") {
        return SavePlan(building, file);
    }
    if (extension == ".step") {
        return SaveStep(building, file);
    }
    if (extension == ".html") {
        return bim::BimProjectReport::WriteHtmlFile(bim::BimProjectReport::GenerateHtmlReport(building), file);
    }
    if (extension == ".xml") {
        return bim::GbXmlWriter::Write(building, file);
    }
    if (extension == ".obj") {
        return bim::BimViewerSession::ExportSceneObj(SceneOf(building), file);
    }
    if (extension == ".stl") {
        return bim::BimExportFormats::WriteBinaryFile(bim::BimExportFormats::ExportSceneBinaryStl(SceneOf(building)), file);
    }
    if (extension == ".gltf") {
        const auto text = bim::GltfExporter::ExportSceneGltfJson(SceneOf(building));
        return text ? bim::GltfExporter::WriteGltfFile(text.value, file) : Result<bool>::Failure(text.error);
    }
    return Result<bool>::Failure("A building cannot be saved as \"" + extension + "\".");
}

Result<bim::IfcDocument> OpenBuilding(const Path& file, const Path& dwgConverter) {
    using Answer = Result<bim::IfcDocument>;
    const std::string extension = ExtensionOf(file);
    if (extension == ".dxf" || extension == ".dwg") {
        bim::IfcDocument building("Building from a plan");
        const auto added = MakeCadBridge(dwgConverter)->ImportDwgOrDxf(building, file);
        return added ? Answer::Success(std::move(building)) : Answer::Failure(added.error);
    }
    if (package::IsModel(package::OwnFileOf(bim::PathText(file.filename())))) {
        document::ComponentLibrary library;
        const auto state = document::LoadDocumentWithoutParts(file, library);
        if (!state) {
            return Answer::Failure(state.error);
        }
        const auto record = state.value.records.find(bim::kBuildingRecord);
        return record == state.value.records.end() ? Answer::Failure("The document has no building.") : bim::IfcDocument::ParseIfc4(record->second);
    }
    return bim::IfcDocument::ImportIfc4(file);
}

} // namespace spark3d::bim_engines
