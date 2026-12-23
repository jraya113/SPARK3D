// Puts drawing files and pictures into the open sketch.
#include "parameter_dialog.hpp"
#include "sketch_canvas.hpp"
#include "spark3d/document/parameter_sheet.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/meshedit/mesh_edit.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#if defined(SPARK3D_HAS_ANIMATION)
#include "spark3d/io/io_pipeline.hpp"
#endif

#include <QBuffer>
#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QImageReader>
#include <QLabel>
#include <QListWidget>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

namespace {

using kernel::Vec2;

constexpr double kReach = 100000.0; // How far from the center point something may lie, in mm


/// The picture as a small file. It is written anew, so the place and the camera that a photo names
/// do not get into the document.
std::shared_ptr<const std::string> DataOf(const QImage& picture) {
    constexpr int kMostPixels = 4000; // Along the longer side
    const bool seeThrough = picture.hasAlphaChannel();
    QImage image = picture.convertToFormat(seeThrough ? QImage::Format_RGBA8888 : QImage::Format_RGB888);
    if (std::max(image.width(), image.height()) > kMostPixels) {
        image = image.scaled(kMostPixels, kMostPixels, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    const QImage bare = QImage(image.constBits(), image.width(), image.height(), image.bytesPerLine(), image.format()).copy();
    QByteArray png;
    QBuffer pngFile(&png);
    pngFile.open(QIODevice::WriteOnly);
    if (!bare.save(&pngFile, "PNG")) {
        return nullptr;
    }
    if (constexpr qsizetype kLarge = 1'000'000; !seeThrough && png.size() > kLarge) { // Photos are much smaller as JPEG.
        QByteArray jpeg;
        QBuffer jpegFile(&jpeg);
        jpegFile.open(QIODevice::WriteOnly);
        if (bare.save(&jpegFile, "JPEG", 88) && jpeg.size() < png.size()) {
            return std::make_shared<const std::string>(jpeg.toStdString());
        }
    }
    return std::make_shared<const std::string>(png.toStdString());
}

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
    const QString file = QFileDialog::getOpenFileName(this, tr("Insert Drawing"), QFileInfo(documentPath_).path(),
                                                      tr("2D drawings (*.dxf *.svg *.pdf)"));
    if (!file.isEmpty()) {
        InsertDrawing(file);
    }
}

#if defined(SPARK3D_HAS_ANIMATION)

bool DesktopWorkspace::InsertDrawing(const QString& path) {
    if (!inSketch_) {
        Refuse(tr("Open a sketch first."));
        return false;
    }
    const std::filesystem::path file(path.toStdU16String());
    const bool isSvg = path.endsWith(QStringLiteral(".svg"), Qt::CaseInsensitive);
    const bool isPdf = path.endsWith(QStringLiteral(".pdf"), Qt::CaseInsensitive);
    int page = 1;
    if (isPdf) {
        QGuiApplication::setOverrideCursor(Qt::WaitCursor);
        const auto pages = io::IoPipeline::CountPdfPages(file);
        QGuiApplication::restoreOverrideCursor();
        if (!pages) {
            Refuse(QString::fromStdString(pages.error));
            return false;
        }
        if (pages.value > 1) {
            ParameterDialog which(tr("Insert Drawing"), this);
            const auto* number = which.AddNumber(QStringLiteral("page"), tr("Page:"), QString(), 1.0, 1.0, pages.value, 0);
            which.AddNote(QStringLiteral("pages"))->setText(tr("%1 pages in the file").arg(pages.value));
            if (!which.Run()) {
                return false;
            }
            page = static_cast<int>(std::lround(number->value()));
        }
    }
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const auto read = isPdf   ? io::IoPipeline::ImportPdf(file, page)
                      : isSvg ? io::IoPipeline::ImportSvg(file)
                              : io::IoPipeline::ImportDxf(file);
    QGuiApplication::restoreOverrideCursor();
    if (!read.ok) {
        Refuse(QString::fromStdString(read.error));
        return false;
    }
    const auto things = ThingsIn(read.value);
    if (things.empty()) {
        Refuse(isPdf ? tr("There are no lines or curves on this page. A scanned page is a picture: use Insert Picture for it.")
                     : tr("There are no lines or curves in this drawing."));
        return false;
    }

    struct Unit {
        const char* name;
        double millimeters;
    };
    static constexpr std::array<Unit, 5> kUnits{{{QT_TR_NOOP("Millimeters"), 1.0},
                                                 {QT_TR_NOOP("Centimeters"), 10.0},
                                                 {QT_TR_NOOP("Meters"), 1000.0},
                                                 {QT_TR_NOOP("Inches"), 25.4},
                                                 {QT_TR_NOOP("Feet"), 304.8}}};
    const double said = read.value.millimetersPerUnit;
    ParameterDialog dlg(tr("Insert Drawing"), this);
    QStringList names;
    std::vector<double> sizes;
    if (said > 0.0) {
        names << tr("As in the file");
        sizes.push_back(said);
    }
    for (const auto& unit : kUnits) {
        names << tr(unit.name);
        sizes.push_back(unit.millimeters);
    }
    const auto* units = dlg.AddChoice(QStringLiteral("units"), tr("Units of the file:"), names);
    std::set<std::string> layers;
    for (const auto& thing : things) {
        layers.insert(thing.layer);
    }
    const QListWidget* list = nullptr;
    if (layers.size() > 1) {
        auto* added = dlg.AddList(QStringLiteral("layers"), tr("Layers:"), false);
        for (const auto& layer : layers) {
            auto* row = new QListWidgetItem(layer.empty() ? tr("(no layer)") : QString::fromStdString(layer), added);
            row->setData(Qt::UserRole, QString::fromStdString(layer));
            row->setCheckState(Qt::Checked);
        }
        list = added;
    }
    auto* place = dlg.AddChoice(QStringLiteral("place"), tr("Place:"),
                                {tr("Corner on the center"), tr("Middle on the center"), tr("As in the file")});
    const auto* construction = dlg.AddCheck(QStringLiteral("construction"), tr("As construction lines"), sketchCanvas_->ConstructionMode());

    const auto chosen = [&]() {
        std::set<std::string> on;
        for (int i = 0; list && i < list->count(); ++i) {
            if (list->item(i)->checkState() == Qt::Checked) {
                on.insert(list->item(i)->data(Qt::UserRole).toString().toStdString());
            }
        }
        const double scale = sizes[static_cast<std::size_t>(std::max(0, units->currentIndex()))];
        std::vector<Drawn> out;
        for (const auto& thing : things) {
            if (list && !on.contains(thing.layer)) {
                continue;
            }
            out.push_back(thing);
            auto& curve = out.back().curve;
            curve.radius *= scale;
            for (auto& at : curve.points) {
                at = {at.u * scale, at.v * (isSvg ? -scale : scale)};
            }
            if (isSvg && curve.kind == kernel::SketchCurveKind::Arc) {
                std::swap(curve.points[1], curve.points[2]); // It turns the other way when it is flipped.
            }
        }
        if (place->currentIndex() != 2 && !out.empty()) {
            const auto [low, high] = CornersOf(out);
            const Vec2 from = place->currentIndex() == 0 ? low : Vec2{0.5 * (low.u + high.u), 0.5 * (low.v + high.v)};
            for (auto& thing : out) {
                for (auto& at : thing.curve.points) {
                    at = {at.u - from.u, at.v - from.v};
                }
            }
        }
        return out;
    };
    auto* note = dlg.AddNote(QStringLiteral("size"));
    const auto describe = [&]() {
        const auto now = chosen();
        const auto [low, high] = CornersOf(now);
        note->setText(now.empty() ? QString()
                                  : tr("%1 by %2 mm").arg(high.u - low.u, 0, 'f', 2).arg(high.v - low.v, 0, 'f', 2));
    };
    describe();
    connect(units, &QComboBox::currentIndexChanged, &dlg, describe);
    if (list) {
        connect(list, &QListWidget::itemChanged, &dlg, describe);
    }
    dlg.SetCheck([&]() {
        const auto now = chosen();
        if (now.empty()) {
            return tr("Choose at least one layer.");
        }
        const auto [low, high] = CornersOf(now);
        const double far = std::max({std::abs(low.u), std::abs(low.v), std::abs(high.u), std::abs(high.v)});
        return far < kReach ? QString() : tr("The drawing would reach more than 100 m from the center point. Choose another unit or place.");
    });
    if (!dlg.Run()) {
        return false;
    }

    std::vector<kernel::ProfileCurve> curves;
    std::vector<Vec2> points;
    for (auto& thing : chosen()) {
        if (thing.curve.points.size() == 1 && thing.curve.kind == kernel::SketchCurveKind::Line) {
            points.push_back(thing.curve.points.front());
        } else {
            curves.push_back(std::move(thing.curve));
        }
    }
    bool fixed = false;
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const auto error = sketchCanvas_->Editor().Insert(curves, points, construction->isChecked(), &fixed);
    QGuiApplication::restoreOverrideCursor();
    if (!EditedSketch(error, tr("Inserted the drawing."))) {
        return false;
    }
    sketchCanvas_->FitAll();
    QStringList left;
    for (const auto& [type, count] : read.value.skipped) {
        left << tr("%1 × %2").arg(count).arg(QString::fromStdString(type));
    }
    QStringList remarks;
    if (fixed) {
        remarks << tr("The drawing has too many circles and arcs to move, so it is fixed in place.");
    }
    if (!left.isEmpty()) {
        remarks << tr("Left out, because a sketch cannot hold them: %1.").arg(left.join(QStringLiteral(", ")));
    }
    if (!remarks.isEmpty()) {
        Refuse(remarks.join(QLatin1Char(' ')));
    }
    return true;
}

#else

bool DesktopWorkspace::InsertDrawing(const QString&) {
    Refuse(tr("This build cannot read drawings."));
    return false;
}

#endif

void DesktopWorkspace::OnInsertPoints() {
    const QString file = QFileDialog::getOpenFileName(this, tr("Insert Points"), QFileInfo(documentPath_).path(),
                                                      document::CanUseExcelFiles() ? tr("Spreadsheets (*.xlsx *.csv)") : tr("CSV Files (*.csv)"));
    if (!file.isEmpty()) {
        InsertPoints(file);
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
    QStringList endings;
    for (const auto& format : QImageReader::supportedImageFormats()) {
        if (format != "svg" && format != "svgz" && format != "pdf") {
            endings << QStringLiteral("*.") + QString::fromLatin1(format);
        }
    }
    const QString file = QFileDialog::getOpenFileName(this, tr("Insert Picture"), QFileInfo(documentPath_).path(),
                                                      tr("Pictures (%1)").arg(endings.join(QLatin1Char(' '))));
    if (!file.isEmpty()) {
        InsertPicture(file);
    }
}

bool DesktopWorkspace::InsertPicture(const QString& path) {
    if (!inSketch_) {
        Refuse(tr("Open a sketch first."));
        return false;
    }
    QImageReader reader(path);
    reader.setAutoTransform(true); // Photos may be stored on their side.
    const QImage picture = reader.read();
    if (picture.isNull()) {
        Refuse(tr("This picture cannot be read: %1").arg(reader.errorString()));
        return false;
    }
    document::SketchImage image;
    image.name = QFileInfo(path).fileName().toStdString();
    image.aspect = static_cast<double>(picture.height()) / picture.width();
    image.data = DataOf(picture);
    if (!image.data) {
        Refuse(tr("This picture cannot be stored."));
        return false;
    }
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
