#include "spark3d/ui/icons/icon_library.hpp"

#include <QDir>
#include <QFile>
#include <QHash>
#include <QIconEngine>
#include <QPainter>
#include <QPixmapCache>
#include <QSvgRenderer>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

// Q_INIT_RESOURCE declares a global symbol, so it must be expanded outside every namespace.
static void InitIconResources() {
    Q_INIT_RESOURCE(spark3d_icons);
}

namespace spark3d::ui::icons {

namespace {

const QString kFolder = QStringLiteral(":/spark3d/ui/icons/svg");

/// The colors that the drawings may use, and what each theme shows instead. The drawings hold the
/// DesktopLight colors, so that any image viewer shows them as they appear in the app.
struct ThemeColor {
    const char* light;
    const char* desktopDark;
    const char* desktopBlueprint;
    const char* tabletLight;
    const char* tabletDark;
};

constexpr std::array kColors{
    ThemeColor{"#1f2a37", "#dfe7f0", "#f2f7ff", "#1c2733", "#f2f5f9"}, // Outline
    ThemeColor{"#eaf3fc", "#6d88a5", "#4f7fbf", "#ffffff", "#465363"}, // Solid, top
    ThemeColor{"#bcd7f0", "#4e6883", "#35629f", "#f1f4f8", "#36414f"}, // Solid, front
    ThemeColor{"#8db6dd", "#384e66", "#1f4377", "#e0e6ee", "#29323e"}, // Solid, side
    ThemeColor{"#1565d8", "#6cb2ff", "#8fd0ff", "#0a6cff", "#5aa7ff"}, // Result of the command, line
    ThemeColor{"#8cc2fa", "#8fc7ff", "#d2ecff", "#d3e5ff", "#7fbcff"}, // Result of the command, top
    ThemeColor{"#4a94ea", "#4397f0", "#8cc9f7", "#a9ccff", "#3d8ef0"}, // Result of the command, front
    ThemeColor{"#2a72c8", "#2a70bd", "#5a9fdc", "#7fb2ff", "#2a6fc4"}, // Result of the command, side
    ThemeColor{"#cfe4fb", "#2b4f78", "#2a5a9c", "#e3efff", "#2a4668"}, // Result of the command, flat area
    ThemeColor{"#d32f2f", "#ff7a70", "#ff8f84", "#e0433a", "#ff7a70"}, // Removed, line
    ThemeColor{"#f7b9b4", "#7d3b3b", "#7a4560", "#fde3e1", "#6b3636"}, // Removed, area
    ThemeColor{"#b86e00", "#f5b942", "#c3dcfb", "#6b7785", "#a9b4c1"}, // Plane, axis or folder, line
    ThemeColor{"#ffd77a", "#7a5a1c", "#3d6eae", "#eef1f5", "#3a4452"}, // Plane, axis or folder, area
    ThemeColor{"#23863a", "#5fd07a", "#7fe3b0", "#0a6cff", "#5aa7ff"}, // Accepted
    ThemeColor{"#8593a3", "#9aa9b9", "#a3bfe2", "#93a0ae", "#93a0ae"}, // Helper line
    ThemeColor{"#16202b", "#10161d", "#050f22", "#1c2733", "#0b1016"}, // Depth of a hole
    ThemeColor{"#ffffff", "#222c38", "#0f2a54", "#ffffff", "#1c2530"}, // Paper, and gaps between lines
};

/// Other names for a drawing.
const QHash<QString, QString>& Aliases() {
    static const QHash<QString, QString> kAliases{
        {QStringLiteral("axis"), QStringLiteral("work-axis")},
        {QStringLiteral("bom"), QStringLiteral("bill-of-materials")},
        {QStringLiteral("fx"), QStringLiteral("parameters")},
        {QStringLiteral("isometric"), QStringLiteral("iso-view")},
        {QStringLiteral("new-project"), QStringLiteral("new")},
        {QStringLiteral("plane"), QStringLiteral("work-plane")},
        {QStringLiteral("rect"), QStringLiteral("rectangle")},
        {QStringLiteral("representations"), QStringLiteral("view-representation")},
        {QStringLiteral("sketch-dimension"), QStringLiteral("dimension")},
        {QStringLiteral("stl"), QStringLiteral("export-stl")},
        {QStringLiteral("visual-style"), QStringLiteral("shaded-edges")},
        {QStringLiteral("viz"), QStringLiteral("appearance")},
        {QStringLiteral("zoom-all"), QStringLiteral("fit")},
    };
    return kAliases;
}

/// Some drawings have a simpler version for 16 px, where their details would blur.
QString DrawingPath(const QString& name, int pixels) {
    constexpr int kLargestSmallIcon = 20;
    const QString simpler = QStringLiteral("%1/small/%2.svg").arg(kFolder, name);
    return pixels <= kLargestSmallIcon && QFile::exists(simpler) ? simpler
                                                                 : QStringLiteral("%1/%2.svg").arg(kFolder, name);
}

QByteArray ThemedSvg(const QString& name, IconTheme theme, int pixels) {
    InitIconResources();
    QFile file(DrawingPath(name, pixels));
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    QByteArray svg = file.readAll();
    if (theme == IconTheme::DesktopLight) {
        return svg;
    }
    constexpr qsizetype kColorLength = 7;
    for (qsizetype at = svg.indexOf('#'); at >= 0; at = svg.indexOf('#', at + 1)) {
        const auto color = QByteArrayView(svg).sliced(at).first(std::min(kColorLength, svg.size() - at));
        const auto match =
            std::find_if(kColors.begin(), kColors.end(), [color](const ThemeColor& c) { return color == c.light; });
        if (match != kColors.end()) {
            svg.replace(at, kColorLength,
                        theme == IconTheme::DesktopDark        ? match->desktopDark
                        : theme == IconTheme::DesktopBlueprint ? match->desktopBlueprint
                        : theme == IconTheme::TabletLight      ? match->tabletLight
                                                               : match->tabletDark);
        }
    }
    return svg;
}

QImage Disabled(const QImage& image) {
    constexpr qreal kOpacity = 0.4;
    // Grayscale formats have no alpha channel, so the shape comes from the original.
    QImage gray = image.convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < gray.height(); ++y) {
        auto* line = reinterpret_cast<QRgb*>(gray.scanLine(y));
        for (int x = 0; x < gray.width(); ++x) {
            const int level = qGray(line[x]);
            line[x] = qRgba(level, level, level, static_cast<int>(std::lround(qAlpha(line[x]) * kOpacity)));
        }
    }
    return gray;
}

class SvgIconEngine : public QIconEngine {
public:
    SvgIconEngine(QString name, IconTheme theme)
        : name_(std::move(name)),
          theme_(theme) {}

    [[nodiscard]] QIconEngine* clone() const override { return new SvgIconEngine(name_, theme_); }

    [[nodiscard]] bool isNull() override { return false; }

    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State) override {
        const int pixels = std::min(size.width(), size.height());
        const QString key = QStringLiteral("spark3d-icon/%1/%2/%3/%4")
                                .arg(name_)
                                .arg(static_cast<int>(theme_))
                                .arg(pixels)
                                .arg(mode == QIcon::Disabled);
        QPixmap result;
        if (!QPixmapCache::find(key, &result)) {
            const QImage image = RenderIcon(name_, theme_, pixels);
            result = QPixmap::fromImage(mode == QIcon::Disabled ? Disabled(image) : image);
            QPixmapCache::insert(key, result);
        }
        return result;
    }

    void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State state) override {
        const qreal scale = painter->device()->devicePixelRatio();
        const int side = std::min(rect.width(), rect.height());
        const int pixels = static_cast<int>(std::lround(side * scale));
        QRect target(0, 0, side, side);
        target.moveCenter(rect.center());
        painter->drawPixmap(target, pixmap(QSize(pixels, pixels), mode, state));
    }

private:
    QString name_;
    IconTheme theme_;
};

QImage RenderSvg(const QString& path, int height) {
    InitIconResources();
    QSvgRenderer renderer(path);
    if (!renderer.isValid() || height <= 0) {
        return {};
    }
    const QSizeF shape = renderer.viewBoxF().size();
    QImage image(static_cast<int>(std::lround(height * shape.width() / shape.height())), height,
                 QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    renderer.render(&painter);
    return image;
}

struct ProgramPictures {
    QString icon = QStringLiteral(":/spark3d/ui/icons/app-icon");
    QString logo = QStringLiteral(":/spark3d/ui/icons/logo.svg");
};

ProgramPictures& Pictures() {
    static ProgramPictures pictures;
    return pictures;
}

IconTheme& DesktopTheme() {
    static IconTheme theme = IconTheme::DesktopLight;
    return theme;
}

} // namespace

QStringList IconNames() {
    InitIconResources();
    QStringList names = QDir(kFolder).entryList({QStringLiteral("*.svg")}, QDir::Files, QDir::Name);
    for (auto& name : names) {
        name.chop(4);
    }
    return names;
}

QString FindIcon(const QString& name) {
    static const QStringList kNames = IconNames();
    const QString drawing = Aliases().value(name, name);
    return kNames.contains(drawing) ? drawing : QString();
}

QStringList ThemeColors() {
    QStringList colors;
    for (const auto& color : kColors) {
        colors << QString::fromLatin1(color.light);
    }
    return colors;
}

IconTheme ThemeFromName(const QString& name) {
    static const QHash<QString, IconTheme> kThemes{
        {QStringLiteral("desktop-dark"), IconTheme::DesktopDark},
        {QStringLiteral("desktop-blueprint"), IconTheme::DesktopBlueprint},
        {QStringLiteral("tablet-light"), IconTheme::TabletLight},
        {QStringLiteral("tablet-dark"), IconTheme::TabletDark},
    };
    return kThemes.value(name, IconTheme::DesktopLight);
}

QImage RenderIcon(const QString& name, IconTheme theme, int pixels) {
    const QString drawing = FindIcon(name);
    if (drawing.isEmpty() || pixels <= 0) {
        return {};
    }
    QSvgRenderer renderer(ThemedSvg(drawing, theme, pixels));
    if (!renderer.isValid()) {
        return {};
    }
    QImage image(pixels, pixels, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    renderer.render(&painter);
    return image;
}

QIcon MakeIcon(const QString& name, IconTheme theme) {
    const QString drawing = FindIcon(name);
    return drawing.isEmpty() ? QIcon() : QIcon(new SvgIconEngine(drawing, theme));
}

QImage RenderLogo(int height) {
    return RenderSvg(Pictures().logo, height);
}

namespace {

QIcon ProgramIcon(const QString& file) {
    // The sparks of the large drawing blur below this size.
    constexpr int kSmallest = 56;
    QIcon icon;
    for (const int pixels : {16, 20, 24, 32, 40, 48, 64, 96, 128, 256}) {
        icon.addPixmap(QPixmap::fromImage(RenderSvg(pixels < kSmallest ? file + QStringLiteral("-small.svg")
                                                                       : file + QStringLiteral(".svg"),
                                                    pixels)));
    }
    return icon;
}

} // namespace

QIcon AppIcon() {
    return ProgramIcon(Pictures().icon);
}

QIcon VaultIcon() {
    return ProgramIcon(QStringLiteral(":/spark3d/ui/icons/vault-icon"));
}

void UseProgramPictures(const QString& icon, const QString& logo) {
    Pictures() = {icon, logo};
}

void SetDesktopIconTheme(IconTheme theme) {
    DesktopTheme() = theme;
}

IconTheme DesktopIconTheme() {
    return DesktopTheme();
}

} // namespace spark3d::ui::icons
