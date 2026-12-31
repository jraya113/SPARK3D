#include "file_preview.hpp"

#include "file_path.hpp"
#include "own_files.hpp"
#include "read_model.hpp"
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
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

using render::Vec3f;

namespace {

constexpr int kFiner = 2; // Drawn this much larger and then made smaller, for smooth edges
constexpr float kMargin = 0.05F;

QString Say(const char* text) { return QCoreApplication::translate("FilePreview", text); }

QString EndingOf(const QString& name) { return name.section(QLatin1Char('.'), -1).toLower(); }

bool IsPicture(const QString& ending) {
    static const QStringList kPictures{QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("bmp")};
    return kPictures.contains(ending);
}

struct PaintedBody {
    std::shared_ptr<const render::Mesh> mesh;
    Vec3f color;
};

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

/// Draws bodies without perspective.
class Painter {
public:
    Painter(int size, const Vec3f& toEye) : size_(size), depth_(Count(), -std::numeric_limits<float>::infinity()), picture_(size, size, QImage::Format_ARGB32), toEye_(Normalized(toEye)) {
        picture_.fill(Qt::transparent);
        right_ = std::abs(toEye_.z) > 0.999F ? Vec3f{1.0F, 0.0F, 0.0F} : Normalized(Cross({0.0F, 0.0F, 1.0F}, toEye_));
        up_ = Cross(toEye_, right_);
        light_ = Normalized(toEye_ + up_ * 0.9F - right_ * 0.5F);
    }

    QImage Paint(const std::vector<PaintedBody>& bodies) {
        Frame(bodies);
        for (const auto& body : bodies) {
            for (const auto& [a, b, c] : body.mesh->triangles) {
                Triangle(*body.mesh, {a, b, c}, body.color);
            }
        }
        for (const auto& body : bodies) {
            for (const auto& edge : body.mesh->sharpEdges) {
                Line(edge.from, edge.to);
            }
        }
        return picture_;
    }

private:
    [[nodiscard]] std::size_t Count() const { return static_cast<std::size_t>(size_) * static_cast<std::size_t>(size_); }
    [[nodiscard]] std::size_t At(int x, int y) const { return static_cast<std::size_t>(y) * static_cast<std::size_t>(size_) + static_cast<std::size_t>(x); }

    /// X and Y in pixels from the upper left corner. Z grows towards the eye.
    [[nodiscard]] Vec3f Seen(const Vec3f& point) const {
        const Vec3f from = point - middle_;
        const float half = static_cast<float>(size_) * 0.5F;
        return {half + Dot(from, right_) * scale_, half - Dot(from, up_) * scale_, Dot(from, toEye_) * scale_};
    }

    void Frame(const std::vector<PaintedBody>& bodies) {
        constexpr float kFar = std::numeric_limits<float>::max();
        std::array<float, 2> low{kFar, kFar};
        std::array<float, 2> high{-kFar, -kFar};
        for (const auto& body : bodies) {
            for (const auto& point : body.mesh->positions) {
                const std::array<float, 2> at{Dot(point, right_), Dot(point, up_)};
                for (std::size_t i = 0; i < at.size(); ++i) {
                    low[i] = std::min(low[i], at[i]);
                    high[i] = std::max(high[i], at[i]);
                }
            }
        }
        middle_ = right_ * ((low[0] + high[0]) * 0.5F) + up_ * ((low[1] + high[1]) * 0.5F);
        const float wide = std::max({high[0] - low[0], high[1] - low[1], 1.0e-6F});
        scale_ = static_cast<float>(size_) * (1.0F - 2.0F * kMargin) / wide;
    }

    void Triangle(const render::Mesh& mesh, const std::array<std::uint32_t, 3>& corners, const Vec3f& color) {
        std::array<Vec3f, 3> p;
        std::array<float, 3> shine{};
        for (std::size_t i = 0; i < corners.size(); ++i) {
            p[i] = Seen(mesh.positions[corners[i]]);
            // A face of an open surface can be seen from its back too.
            const Vec3f& normal = mesh.normals[corners[i]];
            shine[i] = 0.5F + 0.5F * std::max(0.0F, Dot(Dot(normal, toEye_) < 0.0F ? -normal : normal, light_));
        }
        const float area = (p[1].x - p[0].x) * (p[2].y - p[0].y) - (p[1].y - p[0].y) * (p[2].x - p[0].x);
        if (!(std::abs(area) > 1.0e-6F)) {
            return;
        }
        const auto [left, right] = std::minmax({p[0].x, p[1].x, p[2].x});
        const auto [top, bottom] = std::minmax({p[0].y, p[1].y, p[2].y});
        for (int y = std::max(0, Whole(top)); y <= std::min(size_ - 1, Whole(bottom)); ++y) {
            auto* line = reinterpret_cast<QRgb*>(picture_.scanLine(y));
            for (int x = std::max(0, Whole(left)); x <= std::min(size_ - 1, Whole(right)); ++x) {
                const float dx = static_cast<float>(x) + 0.5F - p[0].x;
                const float dy = static_cast<float>(y) + 0.5F - p[0].y;
                const float u = (dx * (p[2].y - p[0].y) - dy * (p[2].x - p[0].x)) / area;
                const float v = ((p[1].x - p[0].x) * dy - (p[1].y - p[0].y) * dx) / area;
                if (u < 0.0F || v < 0.0F || u + v > 1.0F) {
                    continue;
                }
                const float z = p[0].z + u * (p[1].z - p[0].z) + v * (p[2].z - p[0].z);
                if (z <= depth_[At(x, y)]) {
                    continue;
                }
                depth_[At(x, y)] = z;
                const float bright = shine[0] + u * (shine[1] - shine[0]) + v * (shine[2] - shine[0]);
                line[x] = qRgb(Level(color.x * bright), Level(color.y * bright), Level(color.z * bright));
            }
        }
    }

    void Line(const Vec3f& from, const Vec3f& to) {
        const Vec3f a = Seen(from);
        const Vec3f way = Seen(to) - a;
        const int steps = std::clamp(Whole(std::max(std::abs(way.x), std::abs(way.y))) + 1, 1, 4 * size_);
        for (int i = 0; i <= steps; ++i) {
            const Vec3f at = a + way * (static_cast<float>(i) / static_cast<float>(steps));
            for (int dy = 0; dy < kFiner; ++dy) {
                for (int dx = 0; dx < kFiner; ++dx) {
                    const int x = Whole(at.x) + dx;
                    const int y = Whole(at.y) + dy;
                    // The edge lies in its faces, so it may be a little behind them.
                    if (x >= 0 && y >= 0 && x < size_ && y < size_ && at.z + 4.0F >= depth_[At(x, y)]) {
                        reinterpret_cast<QRgb*>(picture_.scanLine(y))[x] = qRgb(38, 44, 54);
                    }
                }
            }
        }
    }

    [[nodiscard]] static int Whole(float value) { return static_cast<int>(std::floor(value)); }
    [[nodiscard]] static int Level(float value) { return std::clamp(static_cast<int>(value * 255.0F + 0.5F), 0, 255); }

    int size_;
    std::vector<float> depth_;
    QImage picture_;
    Vec3f toEye_;
    Vec3f right_;
    Vec3f up_;
    Vec3f light_;
    Vec3f middle_;
    float scale_ = 1.0F;
};

Vec3f ColorOf(const std::array<double, 3>& color) {
    return {static_cast<float>(color[0]), static_cast<float>(color[1]), static_cast<float>(color[2])};
}

QImage PreviewOfModel(const std::filesystem::path& file, int size, QString& problem, int page) {
    document::DocumentSession session;
    const auto state = ReadModel(file, session);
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
    return Painter(size * kFiner, kDirections[direction].toEye).Paint(bodies).scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

QImage PreviewOfDrawing(const std::filesystem::path& file, int size, QString& problem, int page) {
    const auto read = sheets::LoadDrawing(file);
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
    return OwnFileOf(name) != package::OwnFile::None || IsPicture(ending);
}

QImage PreviewOf(const std::filesystem::path& file, int size, QString& problem, int page) {
    const QString ending = EndingOf(QString::fromStdU16String(file.filename().u16string()));
    const auto kind = package::OwnFileAt(file);
    if (kind == package::OwnFile::Drawing) {
        return PreviewOfDrawing(file, size, problem, page);
    }
    if (kind == package::OwnFile::Presentation) {
        const auto presentation = document::LoadPresentation(file);
        if (!presentation) {
            problem = QString::fromStdString(presentation.error);
            return {};
        }
        return PreviewOfModel(document::ComponentPath(presentation.value.model), size, problem, page);
    }
    if (package::IsModel(kind)) {
        return PreviewOfModel(file, size, problem, page);
    }
    if (IsPicture(ending)) {
        return PreviewOfPicture(file, size, problem);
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
    }
    return names;
}

} // namespace spark3d::ui::desktop
