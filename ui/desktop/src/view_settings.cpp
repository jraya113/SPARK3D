#include "spark3d/ui/desktop/view_settings.hpp"

#include "settings.hpp"

#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>

#include <algorithm>
#include <array>
#include <cmath>

namespace spark3d::ui::desktop {

namespace {

using kernel::Vec3;

QJsonArray ToJson(const std::array<double, 3>& values) {
    return {values[0], values[1], values[2]};
}

std::optional<std::array<double, 3>> ToArray(const QJsonValue& value) {
    const QJsonArray list = value.toArray();
    std::array<double, 3> out{};
    if (list.size() != 3) {
        return std::nullopt;
    }
    for (int i = 0; i < 3; ++i) {
        out[static_cast<std::size_t>(i)] = list[i].toDouble(std::nan(""));
        if (!std::isfinite(out[static_cast<std::size_t>(i)])) {
            return std::nullopt;
        }
    }
    return out;
}

double Distance(const std::array<double, 3>& a, const std::array<double, 3>& b) {
    return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
}

std::optional<viewport::CameraState> ToCamera(const QJsonObject& json) {
    const auto position = ToArray(json[QLatin1String("position")]);
    const auto focal = ToArray(json[QLatin1String("target")]);
    const auto up = ToArray(json[QLatin1String("up")]);
    viewport::CameraState camera;
    camera.parallelScale = json[QLatin1String("scale")].toDouble();
    camera.viewAngle = json[QLatin1String("angle")].toDouble();
    camera.parallelProjection = json[QLatin1String("parallel")].toBool();
    if (!position || !focal || !up || Distance(*position, *focal) < 1.0e-9 || Distance(*up, {}) < 1.0e-9 ||
        !std::isfinite(camera.parallelScale) || camera.parallelScale <= 0.0 || !(camera.viewAngle > 0.1) ||
        !(camera.viewAngle < 179.0)) {
        return std::nullopt;
    }
    camera.position = *position;
    camera.focalPoint = *focal;
    camera.viewUp = *up;
    return camera;
}

/// The frame with this front and top, made square. Empty when they do not fit together.
std::optional<viewport::CubeFrame> ToFrame(const QJsonObject& json) {
    const auto back = ToArray(json[QLatin1String("back")]);
    const auto up = ToArray(json[QLatin1String("up")]);
    if (!back || !up || std::abs(Distance(*back, {}) - 1.0) > 1.0e-6 || std::abs(Distance(*up, {}) - 1.0) > 1.0e-6) {
        return std::nullopt;
    }
    const auto& b = *back;
    const auto& u = *up;
    if (std::abs(b[0] * u[0] + b[1] * u[1] + b[2] * u[2]) > 1.0e-6) {
        return std::nullopt;
    }
    return viewport::CubeFrame{{b[1] * u[2] - b[2] * u[1], b[2] * u[0] - b[0] * u[2], b[0] * u[1] - b[1] * u[0]},
                               {b[0], b[1], b[2]},
                               {u[0], u[1], u[2]}};
}

template <typename T>
T ReadChoice(const QSettings& settings, const char* name, T standard, T last) {
    const int value = settings.value(QLatin1String(name), static_cast<int>(standard)).toInt();
    return value >= 0 && value <= static_cast<int>(last) ? static_cast<T>(value) : standard;
}

} // namespace

ViewOptions LoadViewOptions() {
    QSettings settings = Settings();
    settings.beginGroup(QStringLiteral("viewCube"));
    const ViewOptions standard;
    const auto flag = [&settings](const char* name, bool value) {
        return settings.value(QLatin1String(name), value).toBool();
    };
    ViewOptions out;
    out.showCube = flag("show", standard.showCube);
    out.corner = ReadChoice(settings, "corner", standard.corner, CubeCorner::BottomLeft);
    out.size = ReadChoice(settings, "size", standard.size, CubeSize::Large);
    out.inactiveOpacity =
        std::clamp(settings.value(QStringLiteral("inactiveOpacity"), standard.inactiveOpacity).toInt(), 0, 100);
    out.snap = flag("snap", standard.snap);
    out.fit = flag("fit", standard.fit);
    out.animate = flag("animate", standard.animate);
    out.upright = flag("upright", standard.upright);
    out.yIsUp = flag("yIsUp", standard.yIsUp);
    out.projection = ReadChoice(settings, "projection", standard.projection, Projection::PerspectiveOrthoFaces);
    return out;
}

void SaveViewOptions(const ViewOptions& options) {
    QSettings settings = Settings();
    settings.beginGroup(QStringLiteral("viewCube"));
    settings.setValue(QStringLiteral("show"), options.showCube);
    settings.setValue(QStringLiteral("corner"), static_cast<int>(options.corner));
    settings.setValue(QStringLiteral("size"), static_cast<int>(options.size));
    settings.setValue(QStringLiteral("inactiveOpacity"), options.inactiveOpacity);
    settings.setValue(QStringLiteral("snap"), options.snap);
    settings.setValue(QStringLiteral("fit"), options.fit);
    settings.setValue(QStringLiteral("animate"), options.animate);
    settings.setValue(QStringLiteral("upright"), options.upright);
    settings.setValue(QStringLiteral("yIsUp"), options.yIsUp);
    settings.setValue(QStringLiteral("projection"), static_cast<int>(options.projection));
}

DocumentView NewDocumentView(const ViewOptions& options) {
    DocumentView view;
    if (options.yIsUp) {
        view.frame = {{1.0, 0.0, 0.0}, {0.0, 0.0, -1.0}, {0.0, 1.0, 0.0}};
    }
    return view;
}

std::string Serialize(const DocumentView& view) {
    const Vec3& back = view.frame.back;
    const Vec3& up = view.frame.up;
    QJsonObject json{{QStringLiteral("cube"), QJsonObject{{QStringLiteral("back"), QJsonArray{back.x, back.y, back.z}},
                                                          {QStringLiteral("up"), QJsonArray{up.x, up.y, up.z}}}},
                     {QStringLiteral("homeFits"), view.homeFits},
                     {QStringLiteral("compass"), view.compass},
                     {QStringLiteral("north"), view.north}};
    if (view.home) {
        json[QStringLiteral("home")] = QJsonObject{{QStringLiteral("position"), ToJson(view.home->position)},
                                                   {QStringLiteral("target"), ToJson(view.home->focalPoint)},
                                                   {QStringLiteral("up"), ToJson(view.home->viewUp)},
                                                   {QStringLiteral("scale"), view.home->parallelScale},
                                                   {QStringLiteral("angle"), view.home->viewAngle},
                                                   {QStringLiteral("parallel"), view.home->parallelProjection}};
    }
    return QJsonDocument(json).toJson(QJsonDocument::Compact).toStdString();
}

DocumentView ParseDocumentView(const std::string& text) {
    const QJsonObject json = QJsonDocument::fromJson(QByteArray::fromStdString(text)).object();
    DocumentView view;
    view.frame = ToFrame(json[QLatin1String("cube")].toObject()).value_or(viewport::CubeFrame{});
    view.home = ToCamera(json[QLatin1String("home")].toObject());
    view.homeFits = json[QLatin1String("homeFits")].toBool(true);
    view.compass = json[QLatin1String("compass")].toBool();
    view.north = json[QLatin1String("north")].toDouble();
    if (!std::isfinite(view.north) || std::abs(view.north) > 360.0) {
        view.north = 0.0;
    }
    return view;
}

} // namespace spark3d::ui::desktop
