#pragma once

#include <QByteArray>
#include <QImage>
#include <QString>

namespace spark3d::ui::desktop {

/// Whether this build can show PDF files.
[[nodiscard]] bool CanShowPdf();

/// How many pages a PDF file has. 0 with a `problem` for the user when it cannot be read.
[[nodiscard]] int PdfPageCount(const QByteArray& file, QString& problem);

/// A page, counted from 0, `size` pixels wide and high at most. Can run on any thread.
[[nodiscard]] QImage PdfPage(const QByteArray& file, int page, int size, QString& problem);

} // namespace spark3d::ui::desktop
