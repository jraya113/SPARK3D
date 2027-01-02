#include "annotation_reports.hpp"

#include "annotation_model.hpp"
#include "background_work.hpp"
#include "file_dialogs.hpp"
#include "model_page.hpp"
#include "parameter_dialog.hpp"
#include "picked_file.hpp"
#include "surface_painting.hpp"
#include "workspace_commands.hpp"
#include "spark3d/document/table_file.hpp"
#include "spark3d/mbd/characteristics.hpp"
#include "spark3d/mbd/control_check.hpp"
#include "spark3d/mbd/qif_file.hpp"
#include "spark3d/render/shape_mesh.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QLabel>
#include <QListWidget>
#include <QSignalBlocker>
#include <QTableWidget>

#include <algorithm>
#include <fstream>
#include <map>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

constexpr const char* kFileType = ".qif";

/// The triangles of all visible bodies, with the face of each
struct PaintedFaces {
    inspection::Surface surface;
    std::vector<mbd::Reference> faces; // By triangle. Without an item for one that is not in the document

    void Add(const document::ICommandSession& session, const std::string& body, const std::map<int, mbd::Reference>& byIndex) {
        const auto shape = session.GetBodyShape(body);
        const auto mesh = shape ? render::MeshOfShape(body, shape.value) : kernel::Result<std::shared_ptr<const render::Mesh>>::Failure(shape.error);
        if (!mesh) {
            return;
        }
        const auto start = static_cast<std::uint32_t>(surface.points.size());
        for (const auto& p : mesh.value->positions) {
            surface.points.push_back({static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)});
        }
        for (std::size_t i = 0; i < mesh.value->triangles.size(); ++i) {
            const auto& corners = mesh.value->triangles[i];
            surface.triangles.push_back({start + corners[0], start + corners[1], start + corners[2]});
            const auto face = byIndex.find(mesh.value->faceOfTriangle[i]);
            faces.push_back(face == byIndex.end() ? mbd::Reference{} : face->second);
        }
    }
};

QString NameFor(const QString& document, const char* ending) { return document + QString::fromLatin1(ending); }

Color ColorOf(mbd::Control control) {
    return control == mbd::Control::Fully ? kGood : control == mbd::Control::Partly ? kWarning
                                                                                    : kBad;
}

} // namespace

void AnnotationReports::OnSaveWebPage() {
#ifdef SPARK3D_HAS_PRESENTATION
    if (!workspace_.RequireBodies()) {
        return;
    }
    const auto camera = workspace_.viewport_ ? workspace_.viewport_->CaptureCameraState() : viewport::CameraState{};
    auto parts = PartsToShare::Of(workspace_);
    const QString file = files::SaveFileName(&workspace_, tr("Save Web Page"), NameFor(workspace_.documentName_, ".html"), tr("Web Page (*.html)"));
    if (file.isEmpty()) {
        return;
    }
    const auto page = PageOf(workspace_.session_, workspace_.documentName_.toStdString(), std::move(parts), camera);
    workspace_.ReportFile(WriteInBackground(&workspace_, tr("Save Web Page"), file, [&page](const std::filesystem::path& path) { return WriteModelPage(page, path); }),
                          tr("Saved the web page: %1. Any web browser opens it, also without a connection.").arg(ShownFile(file)));
#else
    workspace_.Refuse(tr("This build cannot export files."));
#endif
}

void AnnotationReports::OnInspectionList() {
    auto& annotations = workspace_.commands_->annotations;
    auto set = annotations.Annotations().set;
    const int count = mbd::NumberCharacteristics(set);
    const auto list = mbd::CharacteristicsOf(set, annotations.Annotations().part);
    if (list.empty()) {
        emit workspace_.StatusMessage(tr("The model has nothing to measure yet. Add sizes or tolerances first."));
        return;
    }
    ParameterDialog panel(tr("Inspection List"), &workspace_);
    panel.AddNote(QStringLiteral("inspectionHelp"))
        ->setText(tr("Every size, tolerance, texture, and note has a number that it keeps, also in later revisions. Click one to see where it is. OK saves the list."));
    auto* rows = panel.AddList(QStringLiteral("characteristics"), tr("To measure or check:"), false);
    rows->setWordWrap(true);
    rows->setFixedHeight(300);
    {
        const QSignalBlocker quiet(rows);
        for (const auto& one : list) {
            const QString text = QString::fromStdString(one.requirement).simplified();
            const QString line = tr("%1: %2 %3").arg(QString::fromStdString(one.number), QString::fromStdString(one.kind), text);
            rows->addItem(one.places > 1 ? tr("%1, in %2 places").arg(line).arg(one.places) : line);
        }
    }
    connect(rows, &QListWidget::currentRowChanged, &panel, [&](int row) {
        if (row >= 0 && static_cast<std::size_t>(row) < list.size()) {
            annotations.SelectAnnotation(list[static_cast<std::size_t>(row)].annotation);
        }
    });
    if (!panel.Run()) {
        return;
    }
    const QString table = document::CanWriteExcel() ? tr("Excel Workbook (*.xlsx);;Table (*.csv)") : tr("Table (*.csv)");
    const QString file = files::SaveFileName(&workspace_, tr("Save Inspection List"), NameFor(workspace_.documentName_, document::CanWriteExcel() ? ".xlsx" : ".csv"),
                                             table + QStringLiteral(";;") + tr("QIF for Measuring Programs (*.qif)"));
    if (file.isEmpty()) {
        return;
    }
    if (count > 0 && !annotations.StoreAnnotations(set, tr("Numbered what has to be measured."))) {
        return;
    }
    const auto product = mbd::ProductDataOf(workspace_.session_, set);
    const double unit = annotations.Annotations().part.Unit();
    const bool isQif = NameWithEnding(file).endsWith(QLatin1String(kFileType), Qt::CaseInsensitive);
    const std::string qif = isQif ? mbd::QifText(list, set, annotations.Annotations().part, product, workspace_.documentName_.toStdString()) : std::string();
    const auto written = WriteInBackground(&workspace_, tr("Save Inspection List"), file, [&](const std::filesystem::path& path) {
        using Out = kernel::Result<bool>;
        if (!isQif) {
            return document::WriteTable(mbd::InspectionTable(list, product, unit), path, "Inspection", {0, 2});
        }
        std::ofstream out(path, std::ios::binary);
        out << qif;
        out.close();
        return out ? Out::Success(true) : Out::Failure("The file could not be written");
    });
    workspace_.ReportFile(written, tr("Saved the inspection list: %1").arg(ShownFile(file)));
}

void AnnotationReports::OnCheckControl() {
    if (!workspace_.RequireBodies()) {
        return;
    }
    const auto& model = workspace_.commands_->annotations.Annotations();
    auto faces = mbd::CheckControl(model.set, model.part);
    std::stable_sort(faces.begin(), faces.end(), [](const auto& a, const auto& b) { return a.control < b.control; });
    ParameterDialog panel(tr("Faces Without Tolerances"), &workspace_);
    panel.SetSection(ParameterDialog::Section::Output);
    auto* note = panel.AddNote(QStringLiteral("facts"));
    note->setTextFormat(Qt::RichText);
    const auto count = [&](mbd::Control control) { return std::ranges::count(faces, control, &mbd::FaceControl::control); };
    note->setText(QStringList{Legend(kGood, tr("Size and place are given: %1").arg(count(mbd::Control::Fully))),
                              Legend(kWarning, tr("Something is missing: %1").arg(count(mbd::Control::Partly))),
                              Legend(kBad, tr("Nothing is written about it: %1").arg(count(mbd::Control::Open)))}
                      .join(QStringLiteral("<br>")));
    auto* list = panel.AddList(QStringLiteral("faces"), tr("Click one to see where it is:"), false);
    list->setWordWrap(true);
    list->setFixedHeight(260);
    std::map<std::string, std::map<int, mbd::Reference>> byIndex;
    std::map<mbd::Reference, mbd::Control> controls;
    {
        const QSignalBlocker quiet(list);
        for (std::size_t i = 0; i < faces.size(); ++i) {
            const auto& [face, control, missing] = faces[i];
            controls[face] = control;
            const auto index = workspace_.session_.ResolveFaceIndex(face.body, face.item);
            if (index) {
                byIndex[face.body][*index] = face;
            }
            if (control != mbd::Control::Fully) {
                auto* line = new QListWidgetItem(tr("%1, face %2: %3").arg(workspace_.NameOfPart(face.body)).arg(index.value_or(0) + 1).arg(QString::fromStdString(missing)), list);
                line->setData(Qt::UserRole, static_cast<int>(i));
            }
        }
    }
    panel.SetShown(list, list->count() > 0);
    PaintedFaces painted;
    for (const auto& [body, indexes] : byIndex) {
        if (!workspace_.hiddenBodies_.contains(body)) {
            painted.Add(workspace_.session_, body, indexes);
        }
    }
    if (workspace_.viewport_) {
        workspace_.viewport_->SetPainting(Paint(painted.surface, [&](std::size_t i) {
            const auto found = controls.find(painted.faces[i]);
            return found == controls.end() ? kBad : ColorOf(found->second);
        }));
    }
    connect(list, &QListWidget::currentItemChanged, &panel, [&](const QListWidgetItem* line) {
        if (line && workspace_.viewport_) {
            const auto& face = faces[static_cast<std::size_t>(line->data(Qt::UserRole).toInt())].face;
            workspace_.viewport_->SetSelectedItems({workspace_.commands_->annotations.ItemOf(face)});
        }
    });
    panel.OnlyClose();
    static_cast<void>(panel.Run());
    if (workspace_.viewport_) {
        workspace_.viewport_->SetPainting(std::nullopt);
    }
}

} // namespace spark3d::ui::desktop
