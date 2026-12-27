#pragma once

#include <QByteArray>
#include <QString>

class QTextDocument;

namespace spark3d::ui::desktop {

/// An HTML page as the content of a PDF file with A4 pages. Empty when it could not be made.
[[nodiscard]] QByteArray PdfOfPage(const QString& html, const QString& title);

/// Makes pictures small enough for the pages of `document`, which has a page size. Starts a new page where a heading
/// would stand alone or a table would be split, if the table fits on one page.
void FitToPages(QTextDocument& document);

} // namespace spark3d::ui::desktop
