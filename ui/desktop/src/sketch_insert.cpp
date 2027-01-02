// Puts drawing files and pictures into the open sketch.
#include "parameter_dialog.hpp"
#include "document_address.hpp"
#include "file_dialogs.hpp"
#include "picked_file.hpp"
#include "picture_file.hpp"
#include "sketch_canvas.hpp"
#include "spark3d/document/parameter_sheet.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/meshedit/mesh_edit.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#if defined(SPARK3D_HAS_ANIMATION)
#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/viewport/measurement.hpp"
#endif

#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLabel>
#include <QListWidget>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

namespace {

using kernel::Vec2;

constexpr double kReach = 100000.0; // How far from the center point something may lie, in mm


#if defined(SPARK3D_HAS_ANIMATION)

/// One thing of a drawing file with the layer that it is on.
struct Drawn {
    kernel::ProfileCurve curve; // One point and no radius for a point
    std::string layer;
};

std::vector<Drawn> ThingsIn(const io::Sketch2DData& file) {
    using kernel::SketchCurveKind;
    std::vector<Drawn> things;
    for (const auto& s : file.segments) {
        things.push_back({{SketchCurveKind::Line, {s.start, s.end}, 0.0}, s.layer});
    }
    for (const auto& poly : file.polylines) {
        const std::size_t count = poly.points.size();
        for (std::size_t i = 0; i + 1 < count || (poly.closed && count > 2 && i < count); ++i) {
            things.push_back({{SketchCurveKind::Line, {poly.points[i], poly.points[(i + 1) % count]}, 0.0}, {}});
        }
    }
    for (const auto& c : file.curves) {
        things.push_back({c.curve, c.layer});
    }
    for (const auto& p : file.points) {
        things.push_back({{SketchCurveKind::Line, {p.at}, 0.0}, p.layer});
    }
    return things;
}

/// Whether the name of a layer says that it holds what belongs to the sheet and not to the part.
bool IsOfTheSheet(const std::string& layer) {
    const QString name = QString::fromStdString(layer).toLower();
    constexpr std::array kWords{"border", "frame", "title", "dim", "text", "note", "annot", "center", "centre"};
    return std::any_of(kWords.begin(), kWords.end(), [&](const char* word) { return name.contains(QLatin1String(word)); });
}

/// The lower left and the upper right corner around the things.
std::pair<Vec2, Vec2> CornersOf(const std::vector<Drawn>& things) {
    Vec2 low{1.0e300, 1.0e300};
    Vec2 high{-1.0e300, -1.0e300};
    for (const auto& thing : things) {
        for (const auto& at : thing.curve.points.size() == 1 && thing.curve.radius <= 0.0 ? thing.curve.points
                                                                                          : kernel::SampleCurve(thing.curve)) {
            low = {std::min(low.u, at.u), std::min(low.v, at.v)};
            high = {std::max(high.u, at.u), std::max(high.v, at.v)};
        }
    }
    return {low, high};
}

#endif

} // namespace

void DesktopWorkspace::OnInsertDrawing() {
    const QString file = files::OpenFileName(this, tr("Insert Drawing"), FolderWith(documentPath_),
                                             tr("2D drawings (*.dxf *.svg *.pdf)"));
    if (!file.isEmpty()) {
        const PickedFile picked(file); // Reading needs a path.
        InsertDrawing(picked.ReadablePath());
    }
}

#if defined(SPARK3D_HAS_ANIMATION)

/// Puts the lines of a file into the sketch
class DrawingInsertion {
public:
    DrawingInsertion(DesktopWorkspace& workspace, const std::filesystem::path& file, bool isSvg, bool isPdf, int page)
        : workspace_(workspace), file_(file), isSvg_(isSvg), isPdf_(isPdf), page_(page) {}

    bool Run();

private:
    struct Unit {
        const char* name;
        double millimeters;
    };

    bool ReadFile();
    void AskPlace();
    std::vector<Drawn> Chosen();
    bool Ask();
    bool Insert();

    DesktopWorkspace& workspace_;
    const std::filesystem::path& file_;
    bool isSvg_;
    bool isPdf_;
    int page_;
    kernel::Result<io::Sketch2DData> read_;
    std::vector<Drawn> things_;
    std::optional<ParameterDialog> dlg_;
    std::vector<double> sizes_;
    const QComboBox* units_ = nullptr;
    QListWidget* list_ = nullptr;
    QComboBox* place_ = nullptr;
    const QCheckBox* construction_ = nullptr;
};

bool DrawingInsertion::Run() {
    if (!ReadFile()) {
        return false;
    }

    AskPlace();

    if (!Ask()) {
        return false;
    }

    if (!Insert()) {
        return false;
    }
    return true;
}

bool DrawingInsertion::ReadFile() {
    if (isPdf_) {
        QGuiApplication::setOverrideCursor(Qt::WaitCursor);
        const auto pages = io::IoPipeline::CountPdfPages(file_);
        QGuiApplication::restoreOverrideCursor();
        if (!pages) {
            workspace_.Refuse(QString::fromStdString(pages.error));
            return false;
        }
        if (pages.value > 1) {
            ParameterDialog which(DesktopWorkspace::tr("Insert Drawing"), &workspace_);
            const auto* number = which.AddNumber(QStringLiteral("page"), DesktopWorkspace::tr("Page:"), QString(), 1.0, 1.0, pages.value, 0);
            which.AddNote(QStringLiteral("pages"))->setText(DesktopWorkspace::tr("%1 pages in the file").arg(pages.value));
            if (!which.Run()) {
                return false;
            }
            page_ = static_cast<int>(std::lround(number->value()));
        }
    }
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    read_ = isPdf_   ? io::IoPipeline::ImportPdf(file_, page_)
            : isSvg_ ? io::IoPipeline::ImportSvg(file_)
                     : io::IoPipeline::ImportDxf(file_);
    QGuiApplication::restoreOverrideCursor();
    if (!read_.ok) {
        workspace_.Refuse(QString::fromStdString(read_.error));
        return false;
    }
    things_ = ThingsIn(read_.value);
    if (things_.empty()) {
        workspace_.Refuse(
            isPdf_ ? DesktopWorkspace::tr(
                         "There are no lines or curves on this page. A scanned page is a picture: use Insert Picture for it.")
                   : DesktopWorkspace::tr("There are no lines or curves in this drawing."));
        return false;
    }
    return true;
}

void DrawingInsertion::AskPlace() {
    static constexpr std::array<Unit, 5> kUnits{{{QT_TR_NOOP("Millimeters"), 1.0},
                                                 {QT_TR_NOOP("Centimeters"), 10.0},
                                                 {QT_TR_NOOP("Meters"), 1000.0},
                                                 {QT_TR_NOOP("Inches"), 25.4},
                                                 {QT_TR_NOOP("Feet"), 304.8}}};
    const double said = read_.value.millimetersPerUnit;
    dlg_.emplace(DesktopWorkspace::tr("Insert Drawing"), &workspace_);
    QStringList names;
    if (said > 0.0) {
        names << DesktopWorkspace::tr("As in the file");
        sizes_.push_back(said);
    }
    for (const auto& unit : kUnits) {
        names << DesktopWorkspace::tr(unit.name);
        sizes_.push_back(unit.millimeters);
    }
    units_ = dlg_->AddChoice(QStringLiteral("units"), DesktopWorkspace::tr("Units of the file:"), names);
    std::set<std::string> layers;
    for (const auto& thing : things_) {
        layers.insert(thing.layer);
    }
    if (layers.size() > 1) {
        auto* added = dlg_->AddList(QStringLiteral("layers"), DesktopWorkspace::tr("Layers:"), false);
        const bool hasOthers = !std::all_of(layers.begin(), layers.end(), IsOfTheSheet);
        QStringList leftOut;
        for (const auto& layer : layers) {
            auto* row = new QListWidgetItem(layer.empty() ? DesktopWorkspace::tr("(no layer)") : QString::fromStdString(layer), added);
            row->setData(Qt::UserRole, QString::fromStdString(layer));
            const bool isLeftOut = hasOthers && IsOfTheSheet(layer);
            row->setCheckState(isLeftOut ? Qt::Unchecked : Qt::Checked);
            if (isLeftOut) {
                leftOut << row->text();
            }
        }
        if (!leftOut.isEmpty()) {
            dlg_->AddNote(QStringLiteral("leftOut"))
                ->setText(
                    DesktopWorkspace::tr("Not checked, because they look like the border, texts or dimensions of a sheet: %1")
                        .arg(leftOut.join(QStringLiteral(", "))));
        }
        list_ = added;
    }
    place_ = dlg_->AddChoice(QStringLiteral("place"), DesktopWorkspace::tr("Place:"),
                             {DesktopWorkspace::tr("Corner on the center"), DesktopWorkspace::tr("Middle on the center"),
                              DesktopWorkspace::tr("As in the file")});
    construction_ = dlg_->AddCheck(QStringLiteral("construction"), DesktopWorkspace::tr("As construction lines"),
                                   workspace_.sketchCanvas_->ConstructionMode());
}

std::vector<Drawn> DrawingInsertion::Chosen() {
    std::set<std::string> on;
    for (int i = 0; list_ && i < list_->count(); ++i) {
        if (list_->item(i)->checkState() == Qt::Checked) {
            on.insert(list_->item(i)->data(Qt::UserRole).toString().toStdString());
        }
    }
    const double scale = sizes_[static_cast<std::size_t>(std::max(0, units_->currentIndex()))];
    std::vector<Drawn> out;
    for (const auto& thing : things_) {
        if (list_ && !on.contains(thing.layer)) {
            continue;
        }
        out.push_back(thing);
        auto& curve = out.back().curve;
        curve.radius *= scale;
        for (auto& at : curve.points) {
            at = {at.u * scale, at.v * (isSvg_ ? -scale : scale)};
        }
        if (isSvg_ && curve.kind == kernel::SketchCurveKind::Arc) {
            std::swap(curve.points[1], curve.points[2]); // It turns the other way when it is flipped.
        }
    }
    if (place_->currentIndex() != 2 && !out.empty()) {
        const auto [low, high] = CornersOf(out);
        const Vec2 from = place_->currentIndex() == 0 ? low : Vec2{0.5 * (low.u + high.u), 0.5 * (low.v + high.v)};
        for (auto& thing : out) {
            for (auto& at : thing.curve.points) {
                at = {at.u - from.u, at.v - from.v};
            }
        }
    }
    return out;
}

bool DrawingInsertion::Ask() {
    auto* note = dlg_->AddNote(QStringLiteral("size"));
    const auto describe = [&]() {
        const auto now = Chosen();
        const auto [low, high] = CornersOf(now);
        note->setText(now.empty() ? QString()
                                  : DesktopWorkspace::tr("%1 by %2")
                                        .arg(viewport::LengthText(high.u - low.u, workspace_.DesktopWorkspace::Unit(), 2),
                                             viewport::LengthText(high.v - low.v, workspace_.DesktopWorkspace::Unit(), 2)));
    };
    describe();
    QObject::connect(units_, &QComboBox::currentIndexChanged, &(*dlg_), describe);
    if (list_) {
        QObject::connect(list_, &QListWidget::itemChanged, &(*dlg_), describe);
    }
    dlg_->SetCheck([&]() {
        const auto now = Chosen();
        if (now.empty()) {
            return DesktopWorkspace::tr("Choose at least one layer.");
        }
        const auto [low, high] = CornersOf(now);
        const double far = std::max({std::abs(low.u), std::abs(low.v), std::abs(high.u), std::abs(high.v)});
        return far < kReach ? QString()
                            : DesktopWorkspace::tr(
                                  "The drawing would reach more than 100 m from the center point. Choose another unit or place.");
    });
    if (!dlg_->Run()) {
        return false;
    }
    return true;
}

bool DrawingInsertion::Insert() {
    std::vector<kernel::ProfileCurve> curves;
    std::vector<Vec2> points;
    for (auto& thing : Chosen()) {
        if (thing.curve.points.size() == 1 && thing.curve.kind == kernel::SketchCurveKind::Line) {
            points.push_back(thing.curve.points.front());
        } else {
            curves.push_back(std::move(thing.curve));
        }
    }
    bool fixed = false;
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const auto error = workspace_.sketchCanvas_->Editor().Insert(curves, points, construction_->isChecked(), &fixed);
    QGuiApplication::restoreOverrideCursor();
    if (!workspace_.EditedSketch(error, DesktopWorkspace::tr("Inserted the drawing."))) {
        return false;
    }
    workspace_.sketchCanvas_->FitAll();
    QStringList left;
    for (const auto& [type, count] : read_.value.skipped) {
        left << DesktopWorkspace::tr("%1 × %2").arg(count).arg(QString::fromStdString(type));
    }
    QStringList remarks;
    if (fixed) {
        remarks << DesktopWorkspace::tr("The drawing has too many circles and arcs to move, so it is fixed in place.");
    }
    if (!left.isEmpty()) {
        remarks << DesktopWorkspace::tr("Left out, because a sketch cannot hold them: %1.").arg(left.join(QStringLiteral(", ")));
    }
    if (!remarks.isEmpty()) {
        workspace_.Refuse(remarks.join(QLatin1Char(' ')));
    }
    return true;
}

bool DesktopWorkspace::InsertDrawing(const QString& path) {
    if (!inSketch_) {
        Refuse(tr("Open a sketch first."));
        return false;
    }
    const std::filesystem::path file(path.toStdU16String());
    const bool isSvg = path.endsWith(QStringLiteral(".svg"), Qt::CaseInsensitive);
    const bool isPdf = path.endsWith(QStringLiteral(".pdf"), Qt::CaseInsensitive);
    int page = 1;
    return DrawingInsertion(*this, file, isSvg, isPdf, page).Run();
}

#else

bool DesktopWorkspace::InsertDrawing(const QString&) {
    Refuse(tr("This build cannot read drawings."));
    return false;
}

#endif

void DesktopWorkspace::OnInsertPoints() {
    const QString file = files::OpenFileName(this, tr("Insert Points"), FolderWith(documentPath_),
                                             document::CanUseExcelFiles() ? tr("Spreadsheets (*.xlsx *.csv)") : tr("CSV Files (*.csv)"));
    if (!file.isEmpty()) {
        const PickedFile picked(file); // Reading needs a path.
        InsertPoints(picked.ReadablePath());
    }
}

bool DesktopWorkspace::InsertPoints(const QString& path) {
    if (!inSketch_) {
        Refuse(tr("Open a sketch first."));
        return false;
    }
    const auto read = document::ReadPointSheet(std::filesystem::path(path.toStdU16String()));
    if (!read.ok) {
        Refuse(QString::fromStdString(read.error));
        return false;
    }
    const auto& points = read.value;
    if (std::any_of(points.begin(), points.end(), [](const Vec2& at) { return std::max(std::abs(at.u), std::abs(at.v)) > kReach; })) {
        Refuse(tr("The points would reach more than 100 m from the center point."));
        return false;
    }
    ParameterDialog dlg(tr("Insert Points"), this);
    const auto* join = dlg.AddChoice(QStringLiteral("join"), tr("Insert as:"), {tr("Points"), tr("Lines"), tr("Spline")});
    dlg.AddNote(QStringLiteral("count"))->setText(tr("%1 points in the file").arg(points.size()));
    dlg.SetCheck([&]() { return join->currentIndex() > 0 && points.size() < 2 ? tr("A line needs at least two points.") : QString(); });
    if (!dlg.Run()) {
        return false;
    }
    std::vector<kernel::ProfileCurve> curves;
    if (join->currentIndex() == 1) {
        for (std::size_t i = 0; i + 1 < points.size(); ++i) {
            curves.push_back({kernel::SketchCurveKind::Line, {points[i], points[i + 1]}, 0.0});
        }
    } else if (join->currentIndex() == 2) {
        curves.push_back({kernel::SketchCurveKind::Spline, points, 0.0});
    }
    if (!EditedSketch(sketchCanvas_->Editor().Insert(curves, curves.empty() ? points : std::vector<Vec2>{}, sketchCanvas_->ConstructionMode()),
                      tr("Inserted %1 points.").arg(points.size()))) {
        return false;
    }
    sketchCanvas_->FitAll();
    return true;
}

void DesktopWorkspace::OnMeshSection() {
    if (!inSketch_) {
        Refuse(tr("Open a sketch first."));
        return;
    }
    struct Section {
        QString body;
        std::vector<meshedit::SectionLine> lines;
    };
    std::vector<Section> sections;
    bool anyMesh = false;
    for (const auto& body : session_.ListBodies()) {
        const auto shape = session_.GetBodyShape(body.id);
        if (!shape || !kernel::IsMesh(shape.value)) {
            continue;
        }
        anyMesh = true;
        auto lines = meshedit::SectionOf(kernel::JoinCorners(kernel::TrianglesOf(shape.value)), openSketch_.plane);
        if (!lines.empty()) {
            sections.push_back({QString::fromStdString(body.name.empty() ? body.id : body.name), std::move(lines)});
        }
    }
    if (sections.empty()) {
        Refuse(anyMesh ? tr("The plane of the sketch does not cut a mesh.") : tr("There is no mesh. Import one, or convert a solid to a mesh."));
        return;
    }
    ParameterDialog dlg(tr("Mesh Section"), this);
    QComboBox* mesh = nullptr;
    if (sections.size() > 1) {
        QStringList names;
        for (const auto& section : sections) {
            names << section.body;
        }
        mesh = dlg.AddChoice(QStringLiteral("mesh"), tr("Mesh:"), names);
    }
    const auto chosen = [&]() -> const Section& { return sections[static_cast<std::size_t>(mesh ? std::max(0, mesh->currentIndex()) : 0)]; };
    auto* tolerance = dlg.AddLength(QStringLiteral("tolerance"), tr("Largest distance from the mesh:"), 0.05, 0.0001, 100.0);
    const auto* construction = dlg.AddCheck(QStringLiteral("construction"), tr("As construction lines"), sketchCanvas_->ConstructionMode());
    const auto curvesNow = [&]() {
        std::vector<kernel::ProfileCurve> curves;
        for (const auto& line : chosen().lines) {
            for (const auto& fitted : meshedit::FitCurves(line, tolerance->value())) {
                using Kind = meshedit::FittedCurve::Kind;
                switch (fitted.kind) {
                case Kind::Line: curves.push_back({kernel::SketchCurveKind::Line, {fitted.start, fitted.end}, 0.0}); break;
                case Kind::Arc: curves.push_back({kernel::SketchCurveKind::Arc, {fitted.center, fitted.start, fitted.end}, 0.0}); break;
                case Kind::Circle: curves.push_back({kernel::SketchCurveKind::Circle, {fitted.center}, fitted.radius}); break;
                }
            }
        }
        return curves;
    };
    auto* note = dlg.AddNote(QStringLiteral("count"));
    const auto describe = [&]() { note->setText(tr("%1 lines and arcs").arg(curvesNow().size())); };
    describe();
    connect(tolerance, &QDoubleSpinBox::valueChanged, &dlg, describe);
    if (mesh) {
        connect(mesh, &QComboBox::currentIndexChanged, &dlg, describe);
    }
    constexpr std::size_t kMostCurves = 2000; // More make the sketch slow.
    dlg.SetCheck([&]() { return curvesNow().size() > kMostCurves ? tr("These are too many lines for a sketch. Allow a larger distance.") : QString(); });
    if (!dlg.Run()) {
        return;
    }
    const auto curves = curvesNow();
    bool fixed = false;
    if (EditedSketch(sketchCanvas_->Editor().Insert(curves, {}, construction->isChecked(), &fixed), tr("Added %1 lines and arcs.").arg(curves.size()))) {
        sketchCanvas_->FitAll();
        if (fixed) {
            Refuse(tr("The section has too many arcs to move, so it is fixed in place."));
        }
    }
}

void DesktopWorkspace::OnInsertPicture() {
    const QString file = AskForPicture(this, tr("Insert Picture"), FolderWith(documentPath_));
    if (!file.isEmpty()) {
        InsertPicture(file);
    }
}

bool DesktopWorkspace::InsertPicture(const QString& path) {
    if (!inSketch_) {
        Refuse(tr("Open a sketch first."));
        return false;
    }
    QString problem;
    const auto picture = ReadPictureFile(path, problem);
    if (!picture) {
        Refuse(problem);
        return false;
    }
    document::SketchImage image;
    image.name = picture->name;
    image.aspect = picture->aspect;
    image.data = std::shared_ptr<const std::string>(picture, &picture->data);
    ParameterDialog dlg(tr("Insert Picture"), this);
    const auto* width = dlg.AddLength(QStringLiteral("width"), tr("Width:"), 100.0, 0.01, kReach);
    const auto* u = dlg.AddLength(QStringLiteral("x"), tr("Lower left corner, X:"), 0.0, -kReach, kReach);
    const auto* v = dlg.AddLength(QStringLiteral("y"), tr("Lower left corner, Y:"), 0.0, -kReach, kReach);
    const auto* shown = dlg.AddNumber(QStringLiteral("opacity"), tr("Opacity:"), QStringLiteral(" %"), 100.0 * image.opacity, 5.0, 100.0, 0);
    dlg.AddNote(QStringLiteral("note"))->setText(tr("The picture stands on a construction line. Move that line, or give it a size."));
    if (!dlg.Run()) {
        return false;
    }
    image.opacity = shown->value() / 100.0;
    if (!EditedSketch(sketchCanvas_->Editor().SetImage(std::move(image), {u->value(), v->value()}, width->value()),
                      tr("Added the picture. Double-click its lower edge to change it."))) {
        return false;
    }
    sketchCanvas_->FitAll();
    return true;
}

void DesktopWorkspace::OnSketchPicture(int imageId) {
    auto& editor = sketchCanvas_->Editor();
    const auto& images = editor.Data().images;
    const auto found = std::find_if(images.begin(), images.end(), [&](const auto& i) { return i.id == imageId; });
    if (found == images.end()) {
        return;
    }
    document::SketchImage image = *found;
    ParameterDialog dlg(tr("Picture"), this);
    dlg.AddNote(QStringLiteral("name"))->setText(QString::fromStdString(image.name));
    const auto* shown = dlg.AddNumber(QStringLiteral("opacity"), tr("Opacity:"), QStringLiteral(" %"), 100.0 * image.opacity, 5.0, 100.0, 0);
    if (dlg.Run()) {
        image.opacity = shown->value() / 100.0;
        EditedSketch(editor.SetImage(std::move(image)), tr("Changed the picture."));
    }
}

} // namespace spark3d::ui::desktop
