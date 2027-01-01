#include "file_preview.hpp"

#include "file_path.hpp"
#include "guide_preview.hpp"
#include "own_files.hpp"
#include "read_model.hpp"
#include "shape_painter.hpp"
#include "spark3d/document/browser_notes.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/presentation_file.hpp"
#include "spark3d/document/representations.hpp"
#include "spark3d/render/shape_mesh.hpp"
#include "spark3d/ui/sheets/drawing_reader.hpp"
#include "spark3d/ui/sheets/sheet_painter.hpp"
#include "spark3d/viewport/pbr_materials.hpp"

#include <QCoreApplication>
#include <QImageReader>
#include <QPainter>

#include <algorithm>
#include <array>
#include <cstddef>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

using render::Vec3f;

namespace {

QString Say(const char* text) { return QCoreApplication::translate("FilePreview", text); }

QString EndingOf(const QString& name) { return name.section(QLatin1Char('.'), -1).toLower(); }

bool IsPicture(const QString& ending) {
    static const QStringList kPictures{QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("bmp")};
    return kPictures.contains(ending);
}

/// Where a model can be looked at from.
struct Direction {
    const char* name;
    Vec3f toEye;
};
const std::array<Direction, 7> kDirections{{{QT_TRANSLATE_NOOP("FilePreview", "Corner"), {1.0F, -1.0F, 0.8F}}, // As the 3D view shows it first
                                            {QT_TRANSLATE_NOOP("FilePreview", "Other Corner"), {-1.0F, 1.0F, -0.8F}},
                                            {QT_TRANSLATE_NOOP("FilePreview", "Front"), {0.0F, -1.0F, 0.0F}},
                                            {QT_TRANSLATE_NOOP("FilePreview", "Back"), {0.0F, 1.0F, 0.0F}},
                                            {QT_TRANSLATE_NOOP("FilePreview", "Left"), {-1.0F, 0.0F, 0.0F}},
                                            {QT_TRANSLATE_NOOP("FilePreview", "Right"), {1.0F, 0.0F, 0.0F}},
                                            {QT_TRANSLATE_NOOP("FilePreview", "Top"), {0.0F, 0.0F, 1.0F}}}};

Vec3f ColorOf(const std::array<double, 3>& color) {
    return {static_cast<float>(color[0]), static_cast<float>(color[1]), static_cast<float>(color[2])};
}

QImage PreviewOfModel(const std::filesystem::path& file, int size, QString& problem, int page, const std::filesystem::path& from) {
    document::DocumentSession session;
    const auto state = ReadModel(file, session, from, true);
    if (!state) {
        problem = QString::fromStdString(state.error);
        return {};
    }
    const auto finish = state.value.properties.find("appearance");
    const auto* preset = finish == state.value.properties.end() ? nullptr : viewport::FindMaterialPreset(finish->second);
    const auto plain = preset ? preset->baseColorRgb : viewport::PbrMaterialSpec{}.baseColorRgb;
    auto colors = document::ReadBrowserNotes(session).bodyColors;
    std::vector<std::string> hidden;
    const auto representations = document::ReadRepresentations(session);
    if (const auto* view = representations.ActiveView()) {
        for (const auto& [body, color] : view->bodyColors) {
            colors[body] = color;
        }
        hidden.assign(view->hiddenBodies.begin(), view->hiddenBodies.end());
    }
    std::vector<PaintedBody> bodies;
    for (const auto& body : session.ListBodies()) {
        if (std::find(hidden.begin(), hidden.end(), body.id) != hidden.end()) {
            continue;
        }
        const auto shape = session.GetBodyShape(body.id);
        if (!shape) {
            continue;
        }
        if (auto mesh = render::MeshOfShape(body.id, shape.value)) {
            const auto own = colors.find(body.id);
            bodies.push_back({std::move(mesh.value), ColorOf(own == colors.end() ? plain : own->second)});
        }
    }
    if (bodies.empty()) {
        problem = Say("There is no body in this model yet.");
        return {};
    }
    const auto direction = static_cast<std::size_t>(std::clamp(page, 0, static_cast<int>(kDirections.size()) - 1));
    return ShapePainter(size * ShapePainter::kFiner, kDirections[direction].toEye).Paint(bodies).scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

QImage PreviewOfDrawing(const std::filesystem::path& file, int size, QString& problem, int page, const std::filesystem::path& from) {
    const auto read = sheets::LoadDrawing(file, from, true);
    if (!read) {
        problem = QString::fromStdString(read.error);
        return {};
    }
    const auto& all = read.value.drawing.sheets;
    const auto used = page >= 0 && page < static_cast<int>(all.size()) ? all.begin() + page : std::find_if(all.begin(), all.end(), sheets::HasContent);
    if (used == all.end()) {
        problem = Say("There is nothing on this drawing yet.");
        return {};
    }
    const auto sheet = read.value.Compose(static_cast<std::size_t>(used - all.begin()));
    if (!(sheet.width > 0.0) || !(sheet.height > 0.0)) {
        problem = Say("There is nothing on this drawing yet.");
        return {};
    }
    const double scale = size / std::max(sheet.width, sheet.height);
    QImage picture(std::max(1, qRound(sheet.width * scale)), std::max(1, qRound(sheet.height * scale)), QImage::Format_ARGB32_Premultiplied);
    picture.fill(Qt::white);
    QPainter painter(&picture);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.scale(scale, scale);
    sheets::SheetLook look;
    look.thinnest = 0.8 / scale;
    sheets::PaintSheet(painter, sheet, look);
    painter.end();
    return picture;
}

QImage PreviewOfPicture(const std::filesystem::path& file, int size, QString& problem) {
    QImageReader reader(QString::fromStdU16String(file.u16string()));
    reader.setAutoTransform(true);
    if (const QSize full = reader.size(); full.width() > size || full.height() > size) {
        reader.setScaledSize(full.scaled(size, size, Qt::KeepAspectRatio));
    }
    const QImage picture = reader.read();
    if (picture.isNull()) {
        problem = reader.errorString();
    }
    return picture;
}

} // namespace

bool HasPreview(const QString& name) {
    const QString ending = EndingOf(name);
    return OwnFileOf(name) != package::OwnFile::None || IsPicture(ending) || IsGuide(name);
}

QImage PreviewOf(const std::filesystem::path& file, int size, QString& problem, int page, const std::filesystem::path& from) {
    const QString ending = EndingOf(QString::fromStdU16String(file.filename().u16string()));
    const auto kind = package::OwnFileAt(file);
    if (kind == package::OwnFile::Drawing) {
        return PreviewOfDrawing(file, size, problem, page, from);
    }
    if (kind == package::OwnFile::Presentation) {
        const auto presentation = document::LoadPresentation(file);
        if (!presentation) {
            problem = QString::fromStdString(presentation.error);
            return {};
        }
        return PreviewOfModel(document::ComponentPath(presentation.value.model), size, problem, page, from);
    }
    if (package::IsModel(kind)) {
        return PreviewOfModel(file, size, problem, page, from);
    }
    if (IsPicture(ending)) {
        return PreviewOfPicture(file, size, problem);
    }
    if (IsGuide(QString::fromStdU16String(file.filename().u16string()))) {
        return PreviewOfGuide(file, size, problem, page);
    }
    problem = Say("There is no preview for this kind of file.");
    return {};
}

QStringList PreviewPages(const std::filesystem::path& file) {
    QStringList names;
    const auto kind = package::OwnFileAt(file);
    if (kind == package::OwnFile::Drawing) {
        if (const auto read = sheets::LoadDrawing(file)) {
            for (const auto& sheet : read.value.drawing.sheets) {
                names << (sheet.name.empty() ? Say("Sheet %1").arg(names.size() + 1) : QString::fromStdString(sheet.name));
            }
        }
    } else if (kind != package::OwnFile::None) {
        for (const auto& direction : kDirections) {
            names << Say(direction.name);
        }
    } else if (IsGuide(QString::fromStdU16String(file.filename().u16string()))) {
        names = GuidePages(file);
    }
    return names;
}

} // namespace spark3d::ui::desktop
