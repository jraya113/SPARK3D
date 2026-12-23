#include "spark3d/ui/tablet/icon_provider.hpp"

#include "spark3d/ui/icons/icon_library.hpp"
#include "spark3d/ui/tablet/tablet_bridge.hpp"

#include <QQmlEngine>
#include <QPointer>
#include <QQuickImageProvider>

#include <algorithm>

namespace spark3d::ui::tablet {

namespace {

class IconProvider : public QQuickImageProvider {
public:
    IconProvider()
        : QQuickImageProvider(QQuickImageProvider::Image) {}

    QImage requestImage(const QString& id, QSize* size, const QSize& requestedSize) override {
        constexpr int kDefaultPixels = 24;
        const int wanted = std::max(requestedSize.width(), requestedSize.height());
        const int pixels = wanted > 0 ? wanted : kDefaultPixels;
        if (id == QLatin1String("logo")) {
            const QImage logo = icons::RenderLogo(requestedSize.height() > 0 ? requestedSize.height() : 64);
            if (size) {
                *size = logo.size();
            }
            return logo;
        }
        QImage image = icons::RenderIcon(id.section(QLatin1Char('/'), 1),
                                         icons::ThemeFromName(id.section(QLatin1Char('/'), 0, 0)), pixels);
        if (image.isNull()) {
            image = QImage(pixels, pixels, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
        }
        if (size) {
            *size = image.size();
        }
        return image;
    }
};

/// The number of the material in the list comes first in the name, and something that changes with
/// the picture after it.
class MaterialPictures : public QQuickImageProvider {
public:
    explicit MaterialPictures(TabletBridge& bridge)
        : QQuickImageProvider(QQuickImageProvider::Image), bridge_(&bridge) {}

    QImage requestImage(const QString& id, QSize* size, const QSize&) override {
        QImage image = bridge_ ? bridge_->MaterialPicture(id.section(QLatin1Char('/'), 0, 0).toInt()) : QImage();
        if (image.isNull()) {
            image = QImage(1, 1, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
        }
        if (size) {
            *size = image.size();
        }
        return image;
    }

private:
    QPointer<TabletBridge> bridge_;
};

} // namespace

void AddMaterialPictures(QQmlEngine& engine, TabletBridge& bridge) {
    engine.addImageProvider(QStringLiteral("spark-materials"), new MaterialPictures(bridge));
}

void AddIconProvider(QQmlEngine& engine) {
    engine.addImageProvider(QStringLiteral("spark-icons"), new IconProvider);
}

} // namespace spark3d::ui::tablet
