#include "spark3d/ui/tablet/icon_provider.hpp"

#include "spark3d/ui/icons/icon_library.hpp"

#include <QQmlEngine>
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

} // namespace

void AddIconProvider(QQmlEngine& engine) {
    engine.addImageProvider(QStringLiteral("spark-icons"), new IconProvider);
}

} // namespace spark3d::ui::tablet
