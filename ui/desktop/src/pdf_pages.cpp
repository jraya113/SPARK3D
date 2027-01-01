#include "pdf_pages.hpp"

#include <QCoreApplication>

#ifdef SPARK3D_HAS_PDF_PAGES
#include <poppler/cpp/poppler-document.h>
#include <poppler/cpp/poppler-global.h>
#include <poppler/cpp/poppler-image.h>
#include <poppler/cpp/poppler-page-renderer.h>
#include <poppler/cpp/poppler-page.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#endif

namespace spark3d::ui::desktop {

namespace {

QString Say(const char* text) { return QCoreApplication::translate("FilePreview", text); }

#ifdef SPARK3D_HAS_PDF_PAGES

constexpr double kPointsPerInch = 72.0;

std::unique_ptr<poppler::document> Load(const QByteArray& file, QString& problem) {
    // Mistakes in a file are no news for who started the program from a terminal.
    [[maybe_unused]] static const bool quiet = [] {
        poppler::set_debug_error_function([](const std::string&, void*) {}, nullptr);
        return true;
    }();
    std::unique_ptr<poppler::document> document(poppler::document::load_from_raw_data(file.constData(), static_cast<int>(file.size())));
    if (!document) {
        problem = Say("The PDF file is damaged.");
    } else if (document->is_locked()) {
        problem = Say("The PDF file needs a password.");
        document.reset();
    }
    return document;
}

#endif

} // namespace

#ifdef SPARK3D_HAS_PDF_PAGES

bool CanShowPdf() { return true; }

int PdfPageCount(const QByteArray& file, QString& problem) {
    const auto document = Load(file, problem);
    return document ? std::max(0, document->pages()) : 0;
}

QImage PdfPage(const QByteArray& file, int page, int size, QString& problem) {
    const auto document = Load(file, problem);
    if (!document) {
        return {};
    }
    const std::unique_ptr<poppler::page> shown(page >= 0 && page < document->pages() ? document->create_page(page) : nullptr);
    const auto box = shown ? shown->page_rect() : poppler::rectf();
    const double longest = std::max(box.width(), box.height());
    if (!shown || !std::isfinite(longest) || box.width() <= 0.0 || box.height() <= 0.0) {
        problem = Say("The PDF file has no such page.");
        return {};
    }
    poppler::page_renderer renderer;
    renderer.set_render_hint(poppler::page_renderer::antialiasing);
    renderer.set_render_hint(poppler::page_renderer::text_antialiasing);
    renderer.set_image_format(poppler::image::format_argb32);
    const double dots = kPointsPerInch * size / longest;
    const auto picture = renderer.render_page(shown.get(), dots, dots);
    if (!picture.is_valid()) {
        problem = Say("The page could not be drawn.");
        return {};
    }
    const QImage seen(reinterpret_cast<const uchar*>(picture.const_data()), // The bytes of a picture, which Qt calls uchar
                      picture.width(), picture.height(), picture.bytes_per_row(), QImage::Format_ARGB32);
    return seen.scaled(QSize(size, size).boundedTo(seen.size()), Qt::KeepAspectRatio, Qt::SmoothTransformation).copy();
}

#else

bool CanShowPdf() { return false; }

int PdfPageCount(const QByteArray& /*file*/, QString& problem) {
    problem = Say("There is no preview for this kind of file.");
    return 0;
}

QImage PdfPage(const QByteArray& /*file*/, int /*page*/, int /*size*/, QString& problem) {
    problem = Say("There is no preview for this kind of file.");
    return {};
}

#endif

} // namespace spark3d::ui::desktop
