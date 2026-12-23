#pragma once

#include "spark3d/document/document_types.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <QImage>
#include <QString>

#include <map>
#include <memory>
#include <string>

class QWidget;

namespace spark3d::ui::desktop {

/// Asks for a picture on the disk. Empty when the user cancels.
[[nodiscard]] QString AskForPicture(QWidget* parent, const QString& title, const QString& folder);

/// The picture as a small file. It is written anew, so the place and the camera that a photo names
/// do not get into the document. Null when that fails.
[[nodiscard]] std::shared_ptr<const std::string> DataOfPicture(const QImage& picture);

/// Reads a picture for the document. Null with the reason in `problem` when it cannot be used.
[[nodiscard]] std::shared_ptr<const document::PictureFile> ReadPictureFile(const QString& path, QString& problem);

/// A picture that a document holds. Null when it is no PNG or JPEG file.
[[nodiscard]] QImage PictureOf(const document::PictureFile& file);

/// The pixels of the pictures in use, so that each one is unpacked only once.
class DecalImages {
public:
    /// Null when the picture cannot be read.
    [[nodiscard]] std::shared_ptr<const viewport::DecalImage> Of(const std::shared_ptr<const document::PictureFile>& file);
    /// Forgets those that nothing else uses any more.
    void Tidy();

private:
    struct Entry {
        std::shared_ptr<const document::PictureFile> file; // Its address is the key
        std::shared_ptr<const viewport::DecalImage> image;
    };
    std::map<const document::PictureFile*, Entry> images_;
};

} // namespace spark3d::ui::desktop
