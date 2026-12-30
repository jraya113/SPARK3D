#include "plan_reader.hpp"
#include "spark3d/bim/plain_text.hpp"
#include "spark3d/bim/sheet_composer.hpp"
#include "spark3d/bim_engines/bim_engines.hpp"
#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/process/temporary_folder.hpp"
#include "svg_pdf.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace spark3d::bim_engines {

namespace {

using bim::Result;

/// A plan without a unit: a building is wider than a meter and narrower than a kilometer
double MetersPerUnit(const io::Sketch2DData& data) {
    if (data.millimetersPerUnit > 0.0) {
        return data.millimetersPerUnit / 1000.0;
    }
    double largest = 0.0;
    for (const auto& s : data.segments) {
        largest = std::max({largest, std::abs(s.end.u - s.start.u), std::abs(s.end.v - s.start.v)});
    }
    return largest > 500.0 ? 0.001 : 1.0;
}

std::vector<PlanLine> LinesOf(const io::Sketch2DData& data) {
    const double scale = MetersPerUnit(data);
    const auto place = [scale](const kernel::Vec2& p) { return bim::Vec3{p.u * scale, p.v * scale, 0.0}; };
    std::vector<PlanLine> lines;
    for (const auto& s : data.segments) {
        lines.push_back({place(s.start), place(s.end), s.layer});
    }
    for (const auto& polyline : data.polylines) {
        for (std::size_t i = 0; i + (polyline.closed ? 0 : 1) < polyline.points.size(); ++i) {
            lines.push_back({place(polyline.points[i]), place(polyline.points[(i + 1) % polyline.points.size()]), ""});
        }
    }
    return lines;
}

class CadBridge final : public bim::ICadInteropBridge {
public:
    explicit CadBridge(std::filesystem::path converter) : converter_(std::move(converter)) {}

    Result<std::size_t> ImportDwgOrDxf(bim::IfcDocument& document, const std::filesystem::path& file) override {
        using Answer = Result<std::size_t>;
        std::string extension = bim::PathText(file.extension());
        std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        kernel::Result<io::Sketch2DData> data;
        if (extension == ".dwg") {
            const process::TemporaryFolder folder("spark3d_plan_");
            const auto dxf = folder.Path() / "plan.dxf";
            const auto converted = io::IoPipeline::ConvertDwgToDxfOutOfProcess(file, dxf, converter_);
            if (!converted) { // Mostly because dwg2dxf is not here: it does not come with SPARK3D.
                return Answer::Failure("This DWG file could not be read. Save the plan as DXF in the program that made it, and open that file.");
            }
            data = io::IoPipeline::ImportDxf(dxf);
        } else {
            data = io::IoPipeline::ImportDxf(file);
        }
        if (!data) {
            return Answer::Failure(data.error);
        }
        const std::size_t added = AddPlan(document, LinesOf(data.value));
        return added > 0 ? Answer::Success(added) : Answer::Failure("The plan has no walls: no two lines are 5 cm to 60 cm apart.");
    }

    Result<bool> ExportRichPdf(const bim::IfcDocument& document, const std::vector<std::string>& sheets,
                               const std::filesystem::path& file) override {
        std::vector<std::string> pages;
        for (const auto& number : sheets) {
            auto page = bim::SheetComposer::ComposeByNumber(document, number);
            if (!page) {
                return Result<bool>::Failure(page.error);
            }
            pages.push_back(std::move(page.value));
        }
        const std::string error = WriteSvgPagesAsPdf(pages, document.ProjectName(), file);
        return error.empty() ? Result<bool>::Success(true) : Result<bool>::Failure(error);
    }

private:
    std::filesystem::path converter_;
};

} // namespace

std::unique_ptr<bim::ICadInteropBridge> MakeCadBridge(std::filesystem::path dwgConverter) {
    return std::make_unique<CadBridge>(std::move(dwgConverter));
}

} // namespace spark3d::bim_engines
