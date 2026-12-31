#pragma once

#include <QImage>
#include <QString>
#include <QStringList>

#include <filesystem>

namespace spark3d::ui::desktop {

/// Whether PreviewOf knows this kind of file. Only the ending of the name counts.
[[nodiscard]] bool HasPreview(const QString& name);

/// A small picture of a part, an assembly, a presentation, a drawing or a picture file, `size` pixels wide and high at
/// most. Does not use the graphics card, and can run on any thread. The files that it is made of have to be where it
/// expects them. Takes long for large models. Empty with a `problem` for the user when there is nothing to show.
/// `page` is one of PreviewPages. Without one, it is what shows the file best.
inline constexpr int kBestPage = -1;
[[nodiscard]] QImage PreviewOf(const std::filesystem::path& file, int size, QString& problem, int page = kBestPage);
/// The names of the pictures that there are of a file: the sheets of a drawing, or the directions to look at a model from.
[[nodiscard]] QStringList PreviewPages(const std::filesystem::path& file);

} // namespace spark3d::ui::desktop
