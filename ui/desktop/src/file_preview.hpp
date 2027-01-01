#pragma once

#include <QImage>
#include <QString>
#include <QStringList>

#include <filesystem>

namespace spark3d::ui::desktop {

/// Whether PreviewOf knows this kind of file. Only the ending of the name counts.
[[nodiscard]] bool HasPreview(const QString& name);

/// A small picture of a part, an assembly, a presentation, a drawing, a picture or a guide such as a PDF file, `size` pixels wide and high at
/// most. Does not use the graphics card, and can run on any thread. The files that it is made of have to be where it
/// expects them. Takes long for large models. Empty with a `problem` for the user when there is nothing to show.
/// `page` is one of PreviewPages. Without one, it is what shows the file best.
/// With `from`, the folder of the file and the ones that it is made of, it takes parts only from there, see ReadModel.
inline constexpr int kBestPage = -1;
[[nodiscard]] QImage PreviewOf(const std::filesystem::path& file, int size, QString& problem, int page = kBestPage,
                               const std::filesystem::path& from = {});
/// The names of the pictures that there are of a file: the sheets of a drawing, the pages of a guide, or the directions to look at a model from.
[[nodiscard]] QStringList PreviewPages(const std::filesystem::path& file);

} // namespace spark3d::ui::desktop
