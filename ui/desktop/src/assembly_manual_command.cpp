// The assembly manual: from the open model to a PDF file
#include "assembly_manual_command.hpp"

#include "assembly_manual_dialog.hpp"
#include "background_work.hpp"
#include "file_dialogs.hpp"
#include "parameter_dialog.hpp"
#include "picked_file.hpp"
#include "spark3d/document/fastener_stack.hpp"
#include "spark3d/document/welds.hpp"
#include "spark3d/ui/sheets/sheet_painter.hpp"

#include <QCoreApplication>

#include <algorithm>
#include <cmath>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

using kernel::Vec3;

QString Tr(const char* text) { return QCoreApplication::translate("spark3d::ui::desktop::AssemblyManual", text); }

Vec3 Cross(const Vec3& a, const Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
double Length(const Vec3& v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }

/// The side that the camera looks from. The usual one without a camera, or for one that looks along its own up.
drawing::Frame FrameFrom(const std::optional<document::PresentationCamera>& camera) {
    const auto usual = drawing::FrameOf(drawing::StandardView::Isometric);
    if (!camera) {
        return usual;
    }
    const auto& to = camera->focalPoint;
    const auto& from = camera->position;
    const Vec3 along{to[0] - from[0], to[1] - from[1], to[2] - from[2]};
    const Vec3 right = Cross(along, {camera->viewUp[0], camera->viewUp[1], camera->viewUp[2]});
    const Vec3 up = Cross(right, along);
    const double rightLength = Length(right);
    const double upLength = Length(up);
    if (rightLength < 1.0e-9 || upLength < 1.0e-9) {
        return usual;
    }
    return {{right.x / rightLength, right.y / rightLength, right.z / rightLength}, {up.x / upLength, up.y / upLength, up.z / upLength}};
}

/// Which bodies have to be in place before a screw, a washer or a nut goes on.
std::map<std::string, std::vector<std::string>> OrderOfFasteners(const document::ICommandSession& session) {
    std::map<std::string, std::vector<std::string>> after;
    for (const auto& stack : document::AnalyzeFasteners(session)) {
        auto& before = after[stack.bodyId];
        before = stack.held;
        if (!stack.threadedPart.empty()) {
            before.push_back(stack.threadedPart);
        }
        for (const auto& washer : stack.washers) {
            after[washer].insert(after[washer].end(), stack.held.begin(), stack.held.end());
        }
        for (const auto& nut : stack.nuts) {
            after[nut].push_back(stack.bodyId);
        }
    }
    return after;
}

/// A weld is made where it is, once all of its parts are there.
void AddWelds(const document::ICommandSession& session, std::map<std::string, std::vector<std::string>>& after) {
    for (const auto& feature : session.ListFeatures()) {
        if (feature.type == document::FeatureType::Weld) {
            after[feature.outputBodyId] = document::JoinedBodies(feature);
        }
    }
}

presentation::ManualModel ModelOf(const ManualSource& source) {
    presentation::ManualModel model;
    model.title = source.title.toStdString();
    const auto fasteners = document::FastenersOf(source.session);
    for (const auto& line : source.lines) {
        auto& part = model.parts.emplace_back();
        part.name = sheets::PartNameOf(line).toStdString();
        part.bodies = line.bodies;
        part.isFastener = line.isFastener || (!line.bodies.empty() && fasteners.contains(line.bodies.front()));
    }
    auto spread = source.spread;
    if (spread.spacing <= 0.0) {
        spread.spacing = 100.0; // A view with the parts together says nothing about the way of a part.
    }
    std::map<std::string, Vec3> apart;
    for (const auto& shift : sheets::ShiftsOf(source.session, spread)) {
        apart[shift.bodyId] = shift.motion.origin;
    }
    auto after = OrderOfFasteners(source.session);
    AddWelds(source.session, after);
    for (const auto& body : source.session.ListBodies()) {
        auto shape = source.session.GetBodyShape(body.id);
        if (!shape || source.hidden.contains(body.id)) {
            continue;
        }
        presentation::ManualBody one;
        one.id = body.id;
        one.shape = std::move(shape.value);
        one.apart = apart[body.id];
        one.after = std::move(after[body.id]);
        if (const auto color = source.colors.find(body.id); color != source.colors.end()) {
            one.color = color->second;
        }
        model.bodies.push_back(std::move(one));
    }
    return model;
}

kernel::Result<bool> Write(QWidget* parent, const presentation::ManualModel& model, const std::vector<presentation::ManualStep>& steps,
                           const presentation::ManualLayout& layout, const QString& file, bool& isStopped) {
    auto pages = kernel::Result<std::vector<drawing::SheetGraphics>>::Failure({});
    isStopped = !RunInBackground(parent, Tr("Assembly Manual"), Tr("Drawing the pages for %1 steps…").arg(steps.size()),
                                 QStringLiteral("manualProgress"), [&](const std::atomic<bool>& canceled) {
                                     pages = presentation::DrawManual(model, steps, layout, [&](double) { return !canceled; });
                                 });
    if (!pages) {
        return kernel::Result<bool>::Failure(pages.error);
    }
    return WritePickedFile(file, [&](const std::filesystem::path& path) {
        return sheets::WriteSheetsPdf(pages.value, QString::fromStdU16String(path.u16string()), QString::fromStdString(model.title));
    });
}

} // namespace

MadeManual MakeAssemblyManual(QWidget* parent, const ManualSource& source) {
    MadeManual made;
    const auto model = ModelOf(source);
    std::vector<presentation::ManualStep> planned;
    if (!RunInBackground(parent, Tr("Assembly Manual"), Tr("Finding an order for the parts…"), QStringLiteral("manualProgress"),
                         [&](const std::atomic<bool>& canceled) { planned = presentation::PlanSteps(model, [&](double) { return !canceled; }); })) {
        return made;
    }
    std::vector<presentation::ManualStep> steps;
    for (const auto& step : source.steps) {
        steps.push_back({step.title, step.bodies});
    }
    steps = presentation::UpdatedSteps(std::move(steps), planned);

    AssemblyManualDialog dialog(model, std::move(steps), planned, ParameterDialog::HostOr(parent));
    if (dialog.exec() != QDialog::Accepted) {
        return made;
    }
    made.isAccepted = true;
    for (const auto& step : dialog.Steps()) {
        made.steps.push_back({step.title, step.bodies});
    }
    made.steps = document::WithInstructions(source.steps, std::move(made.steps));
    made.file = files::SaveFileName(parent, Tr("Save Assembly Manual"), source.title + QStringLiteral(" Manual.pdf"), Tr("PDF Files (*.pdf)"));
    if (made.file.isEmpty()) {
        return made;
    }
    auto layout = dialog.Layout();
    layout.view = FrameFrom(source.camera);
    bool isStopped = false;
    auto written = Write(parent, model, dialog.Steps(), layout, made.file, isStopped);
    if (!isStopped) {
        made.written = std::move(written);
    }
    return made;
}

} // namespace spark3d::ui::desktop
