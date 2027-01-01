#pragma once

#include <QImage>
#include <QString>
#include <QStringList>

#include <filesystem>

namespace spark3d::ui::desktop {

/// Pictures of files to read: PDF files, web pages, Markdown, texts, and work instructions from Instructor.
/// By the ending of the name alone.
[[nodiscard]] bool IsGuide(const QString& name);

/// A page, counted from 0, `size` pixels wide and high at most. Empty with a `problem` for the user. Can run on any thread.
/// Loads nothing but this file, so a web page shows no pictures from elsewhere.
[[nodiscard]] QImage PreviewOfGuide(const std::filesystem::path& file, int size, QString& problem, int page);
/// The names of its pages. An instruction has an overview and its steps.
[[nodiscard]] QStringList GuidePages(const std::filesystem::path& file);

} // namespace spark3d::ui::desktop
