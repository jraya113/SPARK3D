#include "picture_file.hpp"
#include "file_dialogs.hpp"
#include "spark3d/ui/files/picked_address.hpp"

#include <QBuffer>
#include <QByteArray>
#include <QCoreApplication>
#include <QFileDialog>
#include <QFileInfo>
#include <QImageReader>
#include <QStringList>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

QString Tr(const char* text) {
    return QCoreApplication::translate("PictureFile", text);
}

} // namespace

QString AskForPicture(QWidget* parent, const QString& title, const QString& folder) {
    QStringList endings;
    for (const auto& format : QImageReader::supportedImageFormats()) {
        if (format != "svg" && format != "svgz" && format != "pdf") {
            endings << QStringLiteral("*.") + QString::fromLatin1(format);
        }
    }
    return files::OpenFileName(parent, title, folder, Tr("Pictures (%1)").arg(endings.join(QLatin1Char(' '))));
}

std::shared_ptr<const std::string> DataOfPicture(const QImage& picture) {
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

std::shared_ptr<const document::PictureFile> ReadPictureFile(const QString& path, QString& problem) {
    picked::File file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        problem = Tr("This picture cannot be read: %1").arg(file.errorString());
        return nullptr;
    }
    QImageReader reader(&file);
    reader.setAutoTransform(true); // Photos may be stored on their side.
    const QImage picture = reader.read();
    if (picture.isNull()) {
        problem = Tr("This picture cannot be read: %1").arg(reader.errorString());
        return nullptr;
    }
    const auto data = DataOfPicture(picture);
    if (!data) {
        problem = Tr("This picture cannot be stored.");
        return nullptr;
    }
    return std::make_shared<const document::PictureFile>(document::PictureFile{
        picked::NameOf(path).toStdString(), *data, static_cast<double>(picture.height()) / picture.width()});
}

QImage PictureOf(const document::PictureFile& file) {
    QByteArray bytes = QByteArray::fromRawData(file.data.data(), static_cast<qsizetype>(file.data.size()));
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    if (const auto format = reader.format(); format != "png" && format != "jpeg") {
        return {}; // A document may come from anywhere, and it only ever stores these two.
    }
    return reader.read();
}

std::shared_ptr<const viewport::DecalImage> DecalImages::Of(const std::shared_ptr<const document::PictureFile>& file) {
    if (!file) {
        return nullptr;
    }
    auto& entry = images_[file.get()];
    if (entry.file) {
        return entry.image;
    }
    entry.file = file;
    QImage picture = PictureOf(*file);
    if (picture.isNull()) {
        return nullptr;
    }
    constexpr int kMostPixels = 2048; // Along the longer side. Every graphics card can take that
    if (std::max(picture.width(), picture.height()) > kMostPixels) {
        picture = picture.scaled(kMostPixels, kMostPixels, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    picture.convertTo(QImage::Format_RGBA8888);
    viewport::DecalImage image{picture.width(), picture.height(), {}};
    const std::size_t row = static_cast<std::size_t>(image.width) * 4;
    image.rgba.reserve(row * static_cast<std::size_t>(image.height));
    for (int y = 0; y < image.height; ++y) {
        const auto* line = picture.constScanLine(y);
        image.rgba.insert(image.rgba.end(), line, line + row);
    }
    entry.image = std::make_shared<const viewport::DecalImage>(std::move(image));
    return entry.image;
}

void DecalImages::Tidy() {
    std::erase_if(images_, [](const auto& each) { return each.second.file.use_count() == 1; });
}

} // namespace spark3d::ui::desktop
