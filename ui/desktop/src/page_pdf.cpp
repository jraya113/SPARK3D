#include "page_pdf.hpp"

#include <QAbstractTextDocumentLayout>
#include <QBuffer>
#include <QFont>
#include <QMarginsF>
#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPalette>
#include <QPdfWriter>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextFrame>

#include <algorithm>
#include <cmath>
#include <vector>

namespace spark3d::ui::desktop {

namespace {

/// A paragraph, or a table as a whole.
struct Piece {
    QTextBlock block;
    QTextFrame* frame = nullptr;
};

std::vector<Piece> PiecesOf(const QTextDocument& document) {
    std::vector<Piece> pieces;
    for (auto it = document.rootFrame()->begin(); !it.atEnd(); ++it) {
        pieces.push_back({it.currentBlock(), it.currentFrame()});
    }
    return pieces;
}

bool HasPicture(const QTextBlock& block) {
    for (auto it = block.begin(); !it.atEnd(); ++it) {
        if (it.fragment().charFormat().isImageFormat()) {
            return true;
        }
    }
    return false;
}

QRectF PlaceOf(const QTextDocument& document, const Piece& piece) {
    const auto* layout = document.documentLayout();
    return piece.frame ? layout->frameBoundingRect(piece.frame) : layout->blockBoundingRect(piece.block);
}

/// Headings belong to what follows them, and titles of pictures to their picture.
bool BelongsToNext(const Piece& piece, const Piece& next) {
    return !piece.frame && (piece.block.blockFormat().headingLevel() > 0 || (!next.frame && !HasPicture(piece.block) && HasPicture(next.block)));
}

void StartPageWith(const Piece& piece) {
    if (piece.frame) {
        auto format = piece.frame->frameFormat();
        format.setPageBreakPolicy(QTextFormat::PageBreak_AlwaysBefore);
        piece.frame->setFrameFormat(format);
    } else {
        QTextBlockFormat format;
        format.setPageBreakPolicy(QTextFormat::PageBreak_AlwaysBefore);
        QTextCursor(piece.block).mergeBlockFormat(format);
    }
}

/// The margins of a web page would come on top of those of the paper, and push tables and pictures to the right.
void DropMargins(QTextDocument& document) {
    for (auto block = document.begin(); block.isValid(); block = block.next()) {
        if (block.blockFormat().leftMargin() > 0.0 || block.blockFormat().rightMargin() > 0.0) {
            QTextBlockFormat format;
            format.setLeftMargin(0);
            format.setRightMargin(0);
            QTextCursor(block).mergeBlockFormat(format);
        }
    }
    auto frames = document.rootFrame()->childFrames();
    frames.prepend(document.rootFrame());
    for (auto* frame : frames) {
        auto format = frame->frameFormat();
        format.setLeftMargin(0);
        format.setRightMargin(0);
        frame->setFrameFormat(format);
    }
}

void ShrinkPictures(QTextDocument& document) {
    auto* handler = document.documentLayout()->handlerForObject(QTextFormat::ImageObject);
    const QSizeF most(document.pageSize().width(), 0.8 * document.pageSize().height()); // With room for a title
    for (auto block = document.begin(); handler && block.isValid(); block = block.next()) {
        std::vector<QTextFragment> pictures;
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            if (it.fragment().charFormat().isImageFormat()) {
                pictures.push_back(it.fragment());
            }
        }
        for (const auto& picture : pictures) {
            const QSizeF size = handler->intrinsicSize(&document, picture.position(), picture.charFormat());
            const double scale = size.isEmpty() ? 1.0 : std::min(most.width() / size.width(), most.height() / size.height());
            if (scale >= 1.0) {
                continue;
            }
            auto format = picture.charFormat().toImageFormat();
            // The format counts in pixels of a screen and the layout in dots of the paper, so ask how many those are.
            constexpr double kProbe = 100.0;
            format.setWidth(kProbe);
            format.setHeight(kProbe);
            const double dots = handler->intrinsicSize(&document, picture.position(), format).height() / kProbe;
            if (dots <= 0.0) {
                continue;
            }
            format.setWidth(std::floor(size.width() * scale / dots));
            format.setHeight(std::floor(size.height() * scale / dots));
            QTextCursor cursor(&document);
            cursor.setPosition(picture.position());
            cursor.setPosition(picture.position() + picture.length(), QTextCursor::KeepAnchor);
            cursor.setCharFormat(format);
        }
    }
}

} // namespace

void FitToPages(QTextDocument& document) {
    DropMargins(document);
    ShrinkPictures(document);
    const double page = document.pageSize().height();
    const auto pageAt = [page](double y) { return static_cast<int>(std::floor(y / page)); };
    const auto pieces = PiecesOf(document);
    for (std::size_t first = 0; first < pieces.size();) {
        std::size_t last = first;
        while (last + 1 < pieces.size() && BelongsToNext(pieces[last], pieces[last + 1])) {
            ++last;
        }
        const double top = PlaceOf(document, pieces[first]).top();
        const double bottom = PlaceOf(document, pieces[last]).bottom() - 1.0;
        // What is longer than a page is split in any case. Only its beginning stays with the heading.
        const bool fits = bottom - top < page;
        const double needed = fits ? bottom : PlaceOf(document, pieces[last]).top() + 0.1 * page;
        const bool isText = first == last && !pieces[first].frame; // Can go on on the next page
        if (first > 0 && !isText && pageAt(top) != pageAt(needed)) {
            StartPageWith(pieces[first]);
        }
        first = last + 1;
    }
}

QByteArray PdfOfPage(const QString& html, const QString& title) {
    QByteArray pdf;
    QBuffer out(&pdf);
    if (!out.open(QIODevice::WriteOnly)) {
        return {};
    }
    QPdfWriter writer(&out);
    writer.setTitle(title);
    writer.setCreator(QStringLiteral("Spark Designer"));
    writer.setPageSize(QPageSize(QPageSize::A4));
    writer.setPageMargins(QMarginsF(25, 20, 25, 15), QPageLayout::Millimeter);
    writer.setResolution(150);
    QTextDocument document;
    document.setDefaultFont(QFont(QStringLiteral("Arial"), 10));
    document.documentLayout()->setPaintDevice(&writer);
    document.setDocumentMargin(0);
    document.setHtml(html);
    const double foot = writer.logicalDpiY() / 2.0; // For the number of the page
    const QSizeF page(writer.width(), std::floor(writer.height() - foot));
    document.setPageSize(page);
    FitToPages(document);
    QPainter painter;
    if (!painter.begin(&writer)) {
        return {};
    }
    painter.setFont(document.defaultFont());
    const int pages = document.pageCount();
    for (int i = 0; i < pages; ++i) {
        if (i > 0) {
            writer.newPage();
        }
        painter.save();
        painter.translate(0.0, -i * page.height());
        QAbstractTextDocumentLayout::PaintContext context;
        context.palette.setColor(QPalette::Text, Qt::black); // Whatever theme the window has
        context.clip = QRectF(QPointF(0.0, i * page.height()), page);
        painter.setClipRect(context.clip);
        document.documentLayout()->draw(&painter, context);
        painter.restore();
        painter.drawText(QRectF(0.0, page.height(), page.width(), foot), Qt::AlignRight | Qt::AlignBottom, QString::number(i + 1));
    }
    painter.end();
    return pdf;
}

} // namespace spark3d::ui::desktop
