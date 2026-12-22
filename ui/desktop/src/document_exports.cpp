#include "document_exports.hpp"

#include "part_number.hpp"
#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <array>
#include <vector>

namespace spark3d::ui::desktop {

namespace {

struct SheetScale {
    double factor;
    const char* label;
};

// ISO 5455 scales, largest first.
constexpr std::array kSheetScales{
    SheetScale{10.0, "10:1"}, SheetScale{5.0, "5:1"},    SheetScale{2.0, "2:1"},     SheetScale{1.0, "1:1"},
    SheetScale{0.5, "1:2"},   SheetScale{0.2, "1:5"},    SheetScale{0.1, "1:10"},    SheetScale{0.05, "1:20"},
    SheetScale{0.02, "1:50"}, SheetScale{0.01, "1:100"}, SheetScale{0.005, "1:200"}, SheetScale{0.002, "1:500"}};

} // namespace

kernel::Result<kernel::Shape> AllBodies(const document::ICommandSession& session) {
    std::vector<kernel::Shape> shapes;
    for (const auto& body : session.ListBodies()) {
        auto shape = session.GetBodyShape(body.id);
        if (!shape) {
            return shape;
        }
        shapes.push_back(std::move(shape.value));
    }
    return kernel::MakeCompound(shapes);
}

io::AssemblyDocument AssemblyOf(const document::ICommandSession& session, const std::string& name) {
    io::AssemblyDocument assembly;
    assembly.name = name;
    for (const auto& body : session.ListBodies()) {
        if (auto shape = session.GetBodyShape(body.id)) {
            assembly.roots.push_back({body.id, std::move(shape.value), {}, false, {}, {}});
        }
    }
    return assembly;
}

kernel::Result<io::DrawingDocument> FrontViewDrawing(
    const kernel::Shape& model, const std::string& title, const std::string& material, const std::string& date) {
    using Out = kernel::Result<io::DrawingDocument>;
    io::DrawingView view;
    view.id = "v_front";
    view.label = "FRONT";
    view.type = io::DrawingViewType::Orthographic;
    view.orthoView = io::OrthoView::Front;
    view.dimensions = {
        {"d_w", io::DimensionType::LinearHorizontal, "bbox_width", {}, {}, {}, 0.0, "mm", ""},
        {"d_h", io::DimensionType::LinearVertical, "bbox_height", {}, {}, {}, 0.0, "mm", ""},
    };
    io::DrawingSheet sheet;
    sheet.id = "sheet_1";
    sheet.name = "Orthographic";
    sheet.titleBlock.title = title;
    sheet.titleBlock.partNumber = title;
    sheet.titleBlock.author.clear(); // The document does not know who drew it.
    sheet.titleBlock.material = material;
    sheet.titleBlock.date = date;
    sheet.views = {view};
    io::DrawingDocument drawing;
    drawing.title = title;
    drawing.sheets = {sheet};
    if (const auto updated = io::IoPipeline::UpdateDrawingDocument(drawing, model); !updated) {
        return Out::Failure(updated.error);
    }

    auto& placed = drawing.sheets.front().views.front();
    const auto& low = placed.geometry.minPt;
    const auto& high = placed.geometry.maxPt;
    // Room for the frame, the dimensions and the title block.
    const double freeWidth = sheet.widthMm - 60.0;
    const double freeHeight = sheet.heightMm - 110.0;
    const SheetScale* scale = nullptr;
    for (const auto& candidate : kSheetScales) {
        if ((high.u - low.u) * candidate.factor <= freeWidth && (high.v - low.v) * candidate.factor <= freeHeight) {
            scale = &candidate;
            break;
        }
    }
    if (!scale) {
        return Out::Failure("The model is too large for a drawing at 1:500");
    }
    placed.scale = scale->factor;
    placed.sheetPosition = {0.5 * sheet.widthMm - 0.5 * (low.u + high.u) * scale->factor,
                            0.5 * sheet.heightMm + 25.0 - 0.5 * (low.v + high.v) * scale->factor};
    drawing.sheets.front().titleBlock.scale = scale->label;
    return Out::Success(std::move(drawing));
}

presentation::PresentationDocument WorkInstructions(
    const document::ICommandSession& session, const std::string& title, const std::string& material) {
    presentation::PresentationDocument doc;
    doc.title = title;
    int index = 0;
    for (const auto& body : session.ListBodies()) {
        const std::string name = body.name.empty() ? body.id : body.name;
        doc.partCatalog.push_back({body.id, name, PartNumber(body.id), material, 1});
        presentation::BuildStep step;
        step.orderIndex = ++index;
        step.id = "step_" + std::to_string(index);
        step.title = "Install " + name;
        step.instructionText = "Position and fasten " + body.id;
        step.partStates.push_back({body.id, true, {}, {0, 0, 1}, 0.0});
        doc.steps.push_back(step);
    }
    return doc;
}

} // namespace spark3d::ui::desktop
