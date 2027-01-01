#include "document_address.hpp"
#include "render_settings.hpp"

#include "picked_file.hpp"
#include "spark3d/render/trees.hpp"
#include "spark3d/viewport/pbr_materials.hpp"

#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::ui::desktop {

namespace {

constexpr int kMostPictureWidth = 2048;
constexpr int kMostPhotoWidth = 4096;
constexpr double kFarthest = 1.0e7;

/// The path as seen from the folder of `document`. Empty when it lies somewhere else.
QString Beside(const QString& document, const QString& file) {
    if (document.isEmpty() || file.isEmpty()) {
        return {};
    }
    const QString place = QDir(FolderWith(document)).relativeFilePath(file);
    const bool below = QDir::isRelativePath(place) && !place.startsWith(QLatin1String("..")) && !place.contains(QLatin1Char(':'));
    return below ? place : QString();
}

/// The opposite. Never follows a document to another folder.
QString FromBeside(const QString& document, const QString& place) {
    const QString clean = QDir::cleanPath(place);
    if (place.isEmpty() || !QDir::isRelativePath(clean) || clean.startsWith(QLatin1String("..")) || clean.contains(QLatin1Char(':'))) {
        return {};
    }
    return QDir(FolderWith(document)).absoluteFilePath(clean);
}

template <typename Choice>
Choice ChoiceIn(const QJsonObject& from, const char* name, Choice usual, Choice last) {
    const int value = from.value(QLatin1String(name)).toInt(static_cast<int>(usual));
    return value >= 0 && value <= static_cast<int>(last) ? static_cast<Choice>(value) : usual;
}
double NumberIn(const QJsonObject& from, const char* name, double usual, double least, double most) {
    const double value = from.value(QLatin1String(name)).toDouble(usual);
    return std::isfinite(value) ? std::clamp(value, least, most) : usual;
}
QColor ColorIn(const QJsonObject& from, const char* name, const QColor& usual) {
    const QColor color(from.value(QLatin1String(name)).toString());
    return color.isValid() ? color : usual;
}

std::shared_ptr<const render::Image> ReadPicture(const QString& file, bool isColor, bool flipGreen) {
    QImageReader reader(file);
    reader.setAutoTransform(true);
    const QSize size = reader.size();
    if (size.isValid() && std::max(size.width(), size.height()) > kMostPictureWidth) {
        reader.setScaledSize(size.scaled(kMostPictureWidth, kMostPictureWidth, Qt::KeepAspectRatio));
    }
    const QImage picture = reader.read().convertToFormat(QImage::Format_RGBA64);
    if (picture.isNull()) {
        return nullptr;
    }
    auto image = std::make_shared<render::Image>();
    image->width = picture.width();
    image->height = picture.height();
    image->pixels.reserve(static_cast<std::size_t>(picture.width()) * static_cast<std::size_t>(picture.height()));
    const auto part = [isColor](quint16 value) {
        const float x = static_cast<float>(value) / 65535.0F;
        return isColor ? render::SrgbToLinear(x) : x;
    };
    for (int y = 0; y < picture.height(); ++y) {
        const auto* line = reinterpret_cast<const QRgba64*>(picture.constScanLine(y));
        for (int x = 0; x < picture.width(); ++x) {
            const float green = part(line[x].green());
            image->pixels.push_back({part(line[x].red()), flipGreen ? 1.0F - green : green, part(line[x].blue())});
        }
    }
    return image;
}

QJsonArray PlaceText(const kernel::Vec3& place) { return {place.x, place.y, place.z}; }
kernel::Vec3 PlaceIn(const QJsonObject& from, const char* name) {
    const QJsonArray numbers = from.value(QLatin1String(name)).toArray();
    const auto at = [&numbers](int i) {
        const double value = numbers.at(i).toDouble();
        return std::isfinite(value) ? std::clamp(value, -kFarthest, kFarthest) : 0.0;
    };
    return {at(0), at(1), at(2)};
}

bool HasAny(const QString& name, std::initializer_list<const char*> words) {
    return std::any_of(words.begin(), words.end(), [&name](const char* word) { return name.contains(QLatin1String(word)); });
}

} // namespace

std::string ToText(const RenderSettings& s, const QString& document, QStringList* left) {
    const auto keep = [&](const QString& file) {
        const QString place = Beside(document, file);
        if (place.isEmpty() && !file.isEmpty() && left) {
            left->append(QFileInfo(file).fileName());
        }
        return place;
    };
    const auto material = [&](const std::string& id) {
        const QString name = QString::fromStdString(id);
        if (!name.startsWith(QLatin1String(kFolderMaterial))) {
            return name;
        }
        const QString place = keep(name.mid(static_cast<int>(QLatin1String(kFolderMaterial).size())));
        return place.isEmpty() ? QString() : QLatin1String(kFolderMaterial) + place;
    };

    QJsonObject out;
    out[QLatin1String("version")] = 1;
    out[QLatin1String("material")] = material(s.material);
    QJsonArray bodies;
    for (const auto& [body, id] : s.bodyMaterials) {
        if (const QString kept = material(id); !kept.isEmpty()) {
            bodies.append(QJsonObject{{QStringLiteral("body"), QString::fromStdString(body)}, {QStringLiteral("material"), kept}});
        }
    }
    for (const auto& [face, id] : s.faceMaterials) {
        if (const QString kept = material(id); !kept.isEmpty()) {
            bodies.append(QJsonObject{{QStringLiteral("body"), QString::fromStdString(face.first)},
                                      {QStringLiteral("face"), QString::fromStdString(face.second)},
                                      {QStringLiteral("material"), kept}});
        }
    }
    out[QLatin1String("materials")] = bodies;
    QJsonArray parts;
    for (const auto& [part, id] : s.partMaterials) {
        if (const QString kept = material(id); !kept.isEmpty()) {
            parts.append(QJsonObject{{QStringLiteral("body"), QString::fromStdString(part.first)},
                                     {QStringLiteral("part"), QString::fromStdString(part.second)},
                                     {QStringLiteral("material"), kept}});
        }
    }
    if (!parts.isEmpty()) {
        out[QLatin1String("partMaterials")] = parts;
    }
    QJsonObject sizes;
    for (const auto& [id, size] : s.folderSizes) {
        const QString folder = QString::fromStdString(id).mid(static_cast<int>(QLatin1String(kFolderMaterial).size()));
        if (const QString place = Beside(document, folder); !place.isEmpty()) {
            sizes[QLatin1String(kFolderMaterial) + place] = size;
        }
    }
    out[QLatin1String("folderSizes")] = sizes;
    out[QLatin1String("lighting")] = static_cast<int>(s.lighting);
    out[QLatin1String("photo")] = keep(s.photo);
    out[QLatin1String("lightTurn")] = s.lightTurn;
    out[QLatin1String("brightness")] = s.brightness;
    out[QLatin1String("sunHeight")] = s.sunHeight;
    out[QLatin1String("lightsFollowCamera")] = s.lightsFollowCamera;
    QJsonArray lamps;
    for (const auto& lamp : s.lamps) {
        lamps.append(QJsonObject{{QStringLiteral("position"), PlaceText(lamp.position)},
                                 {QStringLiteral("target"), PlaceText(lamp.target)},
                                 {QStringLiteral("color"), lamp.color.name()},
                                 {QStringLiteral("brightness"), lamp.brightness},
                                 {QStringLiteral("size"), lamp.size},
                                 {QStringLiteral("beam"), lamp.beam},
                                 {QStringLiteral("on"), lamp.on}});
    }
    if (!lamps.isEmpty()) {
        out[QLatin1String("lamps")] = lamps;
    }
    if (s.sun != RenderSun{}) {
        QJsonObject sun{{QStringLiteral("byPlace"), s.sun.isByPlace}, {QStringLiteral("month"), s.sun.month},
                        {QStringLiteral("day"), s.sun.day}, {QStringLiteral("hour"), s.sun.hour}};
        if (s.sun.zone) {
            sun[QLatin1String("zone")] = *s.sun.zone;
        }
        out[QLatin1String("sun")] = sun;
    }
    if (s.trees > 0) {
        out[QLatin1String("trees")] = s.trees;
    }
    out[QLatin1String("ground")] = static_cast<int>(s.ground);
    out[QLatin1String("groundMaterial")] = QString::fromStdString(s.groundMaterial);
    out[QLatin1String("backdrop")] = static_cast<int>(s.backdrop);
    out[QLatin1String("backdropTop")] = s.backdropTop.name();
    out[QLatin1String("backdropBottom")] = s.backdropBottom.name();
    out[QLatin1String("edgeRadius")] = s.edgeRadius;
    out[QLatin1String("aperture")] = s.aperture;
    out[QLatin1String("tone")] = static_cast<int>(s.tone.tone);
    out[QLatin1String("exposure")] = static_cast<double>(s.tone.exposure);
    out[QLatin1String("smooth")] = s.tone.smooth;
    out[QLatin1String("automatic")] = s.tone.automatic;
    out[QLatin1String("width")] = s.width;
    out[QLatin1String("height")] = s.height;
    out[QLatin1String("passes")] = s.passes;
    return QJsonDocument(out).toJson(QJsonDocument::Compact).toStdString();
}

std::optional<RenderSettings> FromText(const std::string& text, const QString& document) {
    const auto parsed = QJsonDocument::fromJson(QByteArray::fromStdString(text));
    if (!parsed.isObject()) {
        return std::nullopt;
    }
    const QJsonObject in = parsed.object();
    const auto material = [&document](const QString& name) -> std::string {
        if (!name.startsWith(QLatin1String(kFolderMaterial))) {
            return name.toStdString();
        }
        const QString folder = FromBeside(document, name.mid(static_cast<int>(QLatin1String(kFolderMaterial).size())));
        return folder.isEmpty() ? std::string() : kFolderMaterial + folder.toStdString();
    };
    RenderSettings s;
    s.material = material(in.value(QLatin1String("material")).toString());
    for (const auto& value : in.value(QLatin1String("materials")).toArray()) {
        const QJsonObject entry = value.toObject();
        const std::string body = entry.value(QLatin1String("body")).toString().toStdString();
        const std::string face = entry.value(QLatin1String("face")).toString().toStdString();
        const std::string id = material(entry.value(QLatin1String("material")).toString());
        if (body.empty() || id.empty()) {
            continue;
        }
        if (face.empty()) {
            s.bodyMaterials[body] = id;
        } else {
            s.faceMaterials[{body, face}] = id;
        }
    }
    for (const auto& value : in.value(QLatin1String("partMaterials")).toArray()) {
        const QJsonObject entry = value.toObject();
        const std::string body = entry.value(QLatin1String("body")).toString().toStdString();
        const std::string part = entry.value(QLatin1String("part")).toString().toStdString();
        const std::string id = material(entry.value(QLatin1String("material")).toString());
        if (!body.empty() && !part.empty() && !id.empty()) {
            s.partMaterials[{body, part}] = id;
        }
    }
    const QJsonObject sizes = in.value(QLatin1String("folderSizes")).toObject();
    for (auto it = sizes.begin(); it != sizes.end(); ++it) {
        if (const std::string id = material(it.key()); !id.empty()) {
            s.folderSizes[id] = std::clamp(it.value().toDouble(100.0), 1.0, 100000.0);
        }
    }
    const RenderSettings usual;
    s.lighting = ChoiceIn(in, "lighting", usual.lighting, render::Lighting::Dark);
    s.photo = FromBeside(document, in.value(QLatin1String("photo")).toString());
    s.lightTurn = NumberIn(in, "lightTurn", 0.0, -180.0, 180.0);
    s.brightness = NumberIn(in, "brightness", 0.0, -5.0, 5.0);
    s.sunHeight = NumberIn(in, "sunHeight", usual.sunHeight, 2.0, 90.0);
    s.lightsFollowCamera = in.value(QLatin1String("lightsFollowCamera")).toBool(true);
    for (const auto& value : in.value(QLatin1String("lamps")).toArray()) {
        if (s.lamps.size() >= kMostLamps) {
            break;
        }
        const QJsonObject entry = value.toObject();
        RenderLamp lamp;
        lamp.position = PlaceIn(entry, "position");
        lamp.target = PlaceIn(entry, "target");
        lamp.color = ColorIn(entry, "color", lamp.color);
        lamp.brightness = NumberIn(entry, "brightness", 0.0, -5.0, 5.0);
        lamp.size = NumberIn(entry, "size", lamp.size, 0.1, 10000.0);
        lamp.beam = NumberIn(entry, "beam", 0.0, 0.0, 170.0);
        lamp.on = entry.value(QLatin1String("on")).toBool(true);
        s.lamps.push_back(lamp);
    }
    if (const QJsonObject sun = in.value(QLatin1String("sun")).toObject(); !sun.isEmpty()) {
        s.sun.isByPlace = sun.value(QLatin1String("byPlace")).toBool(false);
        s.sun.month = static_cast<int>(NumberIn(sun, "month", s.sun.month, 1.0, 12.0));
        s.sun.day = static_cast<int>(NumberIn(sun, "day", s.sun.day, 1.0, 31.0));
        s.sun.hour = NumberIn(sun, "hour", s.sun.hour, 0.0, 24.0);
        if (sun.contains(QLatin1String("zone"))) {
            s.sun.zone = NumberIn(sun, "zone", 0.0, -12.0, 14.0);
        }
    }
    s.trees = static_cast<int>(NumberIn(in, "trees", 0.0, 0.0, render::kMostTrees));
    s.ground = ChoiceIn(in, "ground", usual.ground, render::Ground::Surface);
    if (const auto id = in.value(QLatin1String("groundMaterial")).toString().toStdString(); render::FindMaterial(id)) {
        s.groundMaterial = id;
    }
    s.backdrop = ChoiceIn(in, "backdrop", usual.backdrop, render::Backdrop::Transparent);
    s.backdropTop = ColorIn(in, "backdropTop", usual.backdropTop);
    s.backdropBottom = ColorIn(in, "backdropBottom", usual.backdropBottom);
    s.edgeRadius = NumberIn(in, "edgeRadius", usual.edgeRadius, -1.0, 100.0);
    s.aperture = NumberIn(in, "aperture", 0.0, 0.0, 64.0);
    s.tone.tone = ChoiceIn(in, "tone", usual.tone.tone, render::Tone::Straight);
    s.tone.exposure = static_cast<float>(NumberIn(in, "exposure", 0.0, -5.0, 5.0));
    s.tone.smooth = in.value(QLatin1String("smooth")).toBool(true);
    s.tone.automatic = in.value(QLatin1String("automatic")).toBool(false);
    s.width = static_cast<int>(NumberIn(in, "width", usual.width, 16.0, 16384.0));
    s.height = static_cast<int>(NumberIn(in, "height", usual.height, 16.0, 16384.0));
    s.passes = static_cast<int>(NumberIn(in, "passes", usual.passes, 1.0, 100000.0));
    return s;
}

render::Vec3f ToLinear(const QColor& color) {
    return {render::SrgbToLinear(static_cast<float>(color.redF())), render::SrgbToLinear(static_cast<float>(color.greenF())),
            render::SrgbToLinear(static_cast<float>(color.blueF()))};
}

render::Material MaterialOfAppearance(const std::string& appearanceId) {
    if (const auto* known = render::FindMaterial(appearanceId)) {
        return *known;
    }
    for (const auto& preset : viewport::GetMaterialPresets()) {
        if (preset.id == appearanceId) {
            render::Material m;
            m.id = preset.id;
            m.name = preset.displayName;
            m.color = {static_cast<float>(preset.baseColorRgb[0]), static_cast<float>(preset.baseColorRgb[1]),
                       static_cast<float>(preset.baseColorRgb[2])};
            m.metallic = static_cast<float>(preset.metallic);
            m.roughness = static_cast<float>(preset.roughness);
            m.coat = static_cast<float>(preset.coatStrength);
            m.coatRoughness = static_cast<float>(preset.coatRoughness);
            m.transmission = preset.opacity < 0.7 ? 1.0F : 0.0F;
            return m;
        }
    }
    return *render::FindMaterial("anodized_aluminum");
}

kernel::Result<std::shared_ptr<const render::Image>> LoadSurroundings(const QString& file) {
    using Out = kernel::Result<std::shared_ptr<const render::Image>>;
    auto read = render::ReadHdr(ToPath(PickedFile(file).ReadablePath()));
    if (!read) {
        return Out::Failure(read.error);
    }
    auto image = std::make_shared<render::Image>(std::move(read.value));
    while (image->width > kMostPhotoWidth && image->height > 1) {
        auto half = std::make_shared<render::Image>();
        half->width = image->width / 2;
        half->height = image->height / 2;
        half->pixels.reserve(static_cast<std::size_t>(half->width) * static_cast<std::size_t>(half->height));
        for (int y = 0; y < half->height; ++y) {
            for (int x = 0; x < half->width; ++x) {
                half->pixels.push_back((image->At(2 * x, 2 * y) + image->At(2 * x + 1, 2 * y) + image->At(2 * x, 2 * y + 1) +
                                        image->At(2 * x + 1, 2 * y + 1)) * 0.25F);
            }
        }
        image = std::move(half);
    }
    return Out::Success(std::move(image));
}

kernel::Result<render::Material> LoadMaterialFolder(const QString& folder) {
    using Out = kernel::Result<render::Material>;
    render::Material m;
    m.id = kFolderMaterial + folder.toStdString();
    m.name = QFileInfo(folder).fileName().toStdString();
    m.color = {1.0F, 1.0F, 1.0F};
    m.roughness = 0.6F;
    bool sawUnreadable = false;
    bool normalPointsUp = false;
    const auto supported = QImageReader::supportedImageFormats();
    for (const auto& file : QDir(folder).entryInfoList(QDir::Files, QDir::Name)) {
        const QString name = file.completeBaseName().toLower();
        const bool isColor = HasAny(name, {"color", "colour", "diff", "albedo"});
        const bool isRoughness = name.contains(QLatin1String("rough"));
        const bool isMetal = name.contains(QLatin1String("metal"));
        const bool isNormal = HasAny(name, {"normal", "_nor", "-nor"});
        if (!isColor && !isRoughness && !isMetal && !isNormal) {
            continue;
        }
        if (!supported.contains(file.suffix().toLower().toLatin1())) {
            sawUnreadable = true;
            continue;
        }
        // Names such as "Metal049A_2K_Roughness" also tell what the material is, so the more
        // telling words come first.
        if (isRoughness) {
            m.images.roughness = ReadPicture(file.absoluteFilePath(), false, false);
        } else if (isNormal) {
            const bool down = HasAny(name, {"normaldx", "nor_dx", "directx"});
            if (!m.images.normal || (!down && !normalPointsUp)) {
                m.images.normal = ReadPicture(file.absoluteFilePath(), false, down);
                normalPointsUp = !down;
            }
        } else if (isColor) {
            m.images.color = ReadPicture(file.absoluteFilePath(), true, false);
        } else if (HasAny(name, {"metalness", "metallic", "_metal", "-metal"})) {
            m.images.metalness = ReadPicture(file.absoluteFilePath(), false, false);
        }
    }
    if (!m.images.color) {
        return Out::Failure(sawUnreadable
                                ? QObject::tr("The color picture in %1 has a format that Spark Designer cannot read. Get it as JPG or PNG").arg(QFileInfo(folder).fileName()).toStdString()
                                : QObject::tr("%1 has no picture with \"color\" or \"diff\" in its name").arg(QFileInfo(folder).fileName()).toStdString());
    }
    return Out::Success(std::move(m));
}

render::Lamp ToLamp(const RenderLamp& lamp) {
    const auto to = [](const kernel::Vec3& p) { return render::Vec3f{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)}; };
    return {to(lamp.position), to(lamp.target), ToLinear(lamp.color), static_cast<float>(std::exp2(lamp.brightness)),
            static_cast<float>(0.5 * lamp.size), static_cast<float>(lamp.beam)};
}

render::Camera ToCamera(const viewport::CameraState& state) {
    const auto to = [](const std::array<double, 3>& p) {
        return render::Vec3f{static_cast<float>(p[0]), static_cast<float>(p[1]), static_cast<float>(p[2])};
    };
    render::Camera camera;
    camera.position = to(state.position);
    camera.target = to(state.focalPoint);
    camera.up = to(state.viewUp);
    camera.viewAngle = static_cast<float>(state.viewAngle);
    camera.parallel = state.parallelProjection;
    camera.parallelHeight = static_cast<float>(2.0 * state.parallelScale);
    return camera;
}

double TurnOf(const viewport::CameraState& state) {
    const double x = state.focalPoint[0] - state.position[0];
    const double y = state.focalPoint[1] - state.position[1];
    if (std::hypot(x, y) < 1.0e-6 * (1.0 + std::abs(state.focalPoint[2] - state.position[2]))) {
        return std::atan2(state.viewUp[1], state.viewUp[0]) * 180.0 / std::numbers::pi - 90.0; // Straight from above
    }
    return std::atan2(y, x) * 180.0 / std::numbers::pi - 90.0;
}

} // namespace spark3d::ui::desktop
