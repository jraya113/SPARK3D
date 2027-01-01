#include "guide_preview.hpp"

#include "pdf_pages.hpp"
#include "shape_painter.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/package/instruction_steps.hpp"
#include "spark3d/render/shape_mesh.hpp"

#include <QAbstractTextDocumentLayout>
#include <QBuffer>
#include <QCoreApplication>
#include <QFile>
#include <QFont>
#include <QImageReader>
#include <QPainter>
#include <QTextDocument>
#include <QUrl>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

namespace {

constexpr qint64 kLargestFile = 64 << 20;
constexpr qint64 kMostText = 200'000; // Bytes of a plain text. Nobody reads more in a preview.
constexpr std::uint64_t kMostUnpacked = 512U << 20U;
constexpr QSizeF kPaper(620.0, 820.0);
constexpr int kMargin = 28;
constexpr int kPicture = 340; // Width and height of a picture in an instruction
constexpr int kMostPages = 500;

enum class Kind { None,
                  Pdf,
                  Web,
                  Markdown,
                  Text,
                  Instruction };

QString Say(const char* text) { return QCoreApplication::translate("FilePreview", text); }

Kind KindOf(const QString& name) {
    const QString ending = name.section(QLatin1Char('.'), -1).toLower();
    const auto is = [&ending](std::initializer_list<const char*> all) { return std::ranges::any_of(all, [&](const char* one) { return ending == QLatin1String(one); }); };
    return !name.contains(QLatin1Char('.')) ? Kind::None
           : is({"pdf"})                    ? (CanShowPdf() ? Kind::Pdf : Kind::None)
           : is({"html", "htm"})            ? Kind::Web
           : is({"md", "markdown"})         ? Kind::Markdown
           : is({"txt", "csv", "log"})      ? Kind::Text
           : is({"winst"})                  ? Kind::Instruction
                                            : Kind::None;
}

QString NameOf(const std::filesystem::path& file) { return QString::fromStdU16String(file.filename().u16string()); }

QByteArray BytesOf(const std::filesystem::path& file, QString& problem, qint64 most = kLargestFile) {
    QFile in(QString::fromStdU16String(file.u16string()));
    if (!in.open(QIODevice::ReadOnly)) {
        problem = in.errorString();
        return {};
    }
    if (most == kLargestFile && in.size() > most) {
        problem = Say("This file is too large for a preview.");
        return {};
    }
    return in.read(most);
}

/// A PNG, JPEG, GIF or BMP picture, no larger than `most`. Other kinds could name further files.
QImage PictureFrom(const QByteArray& bytes, QSize most) {
    QByteArray copy = bytes;
    QBuffer buffer(&copy);
    QImageReader reader(&buffer);
    const auto format = reader.format();
    if (format != "png" && format != "jpeg" && format != "gif" && format != "bmp") {
        return {};
    }
    reader.setAutoTransform(true);
    if (const QSize full = reader.size(); full.width() > most.width() || full.height() > most.height()) {
        reader.setScaledSize(full.scaled(most, Qt::KeepAspectRatio).expandedTo({1, 1}));
    }
    return reader.read();
}

/// A text with pictures that takes nothing from outside: a file of a vault must not reach for other files or the internet.
class ClosedDocument final : public QTextDocument {
public:
    ClosedDocument() {
        setDocumentMargin(kMargin);
        QFont font;
        font.setPixelSize(13);
        setDefaultFont(font);
        setDefaultStyleSheet(QStringLiteral("h1 { font-size: 22px; } h2 { font-size: 17px; } pre, code { font-family: monospace; }"));
    }

protected:
    QVariant loadResource(int type, const QUrl& name) override {
        if (type != ImageResource) {
            return QByteArray();
        }
        QImage picture;
        if (name.scheme() == QLatin1String("data")) {
            const QByteArray all = name.toEncoded(QUrl::FullyEncoded);
            const auto comma = all.indexOf(',');
            if (comma > 0 && all.first(comma).endsWith(";base64")) {
                picture = PictureFrom(QByteArray::fromBase64(QByteArray::fromPercentEncoding(all.sliced(comma + 1))), (kPaper - QSizeF(2.0 * kMargin, 2.0 * kMargin)).toSize());
            }
        }
        if (picture.isNull()) { // Something must be here, or Qt looks for a file with this name.
            picture = QImage(1, 1, QImage::Format_ARGB32_Premultiplied);
            picture.fill(Qt::transparent);
        }
        return picture;
    }
};

void Lay(QTextDocument& document) { document.setPageSize(kPaper); }

QImage Painted(QTextDocument& document, int page, int size, QString& problem) {
    Lay(document);
    if (page < 0 || page >= document.pageCount()) {
        problem = Say("There is no such page.");
        return {};
    }
    const double scale = size / std::max(kPaper.width(), kPaper.height());
    QImage picture((kPaper * scale).toSize().expandedTo({1, 1}), QImage::Format_ARGB32_Premultiplied);
    picture.fill(Qt::white);
    QPainter painter(&picture);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
    painter.scale(scale, scale);
    const QRectF seen(0.0, page * kPaper.height(), kPaper.width(), kPaper.height());
    painter.translate(0.0, -seen.top());
    painter.setClipRect(seen);
    QAbstractTextDocumentLayout::PaintContext look;
    look.clip = seen;
    look.palette.setColor(QPalette::Text, Qt::black); // Also when the window is dark
    document.documentLayout()->draw(&painter, look);
    painter.end();
    return picture;
}

/// Reads a web page, Markdown or a text.
bool Fill(ClosedDocument& document, const std::filesystem::path& file, Kind kind, QString& problem) {
    const QByteArray bytes = BytesOf(file, problem, kind == Kind::Text ? kMostText : kLargestFile);
    if (!problem.isEmpty()) {
        return false;
    }
    const QString text = QString::fromUtf8(bytes);
    if (kind == Kind::Web) {
        document.setHtml(text);
    } else if (kind == Kind::Markdown) {
        document.setMarkdown(text, QTextDocument::MarkdownFeatures(QTextDocument::MarkdownDialectGitHub) | QTextDocument::MarkdownNoHTML);
    } else {
        document.setPlainText(text);
    }
    if (document.isEmpty()) {
        problem = Say("There is nothing in this file yet.");
    }
    return problem.isEmpty();
}

// --- Instructions ---

struct Instruction {
    package::Reader file;
    package::InstructionSteps content;
};

std::optional<Instruction> OpenInstruction(const std::filesystem::path& path, QString& problem) {
    std::string why;
    auto reader = package::Reader::OpenFile(path, &why);
    if (reader && reader->UnpackedSize() > kMostUnpacked) {
        problem = Say("This file is too large for a preview.");
        return std::nullopt;
    }
    auto content = reader ? package::ReadInstructionSteps(*reader, why) : std::nullopt;
    if (!reader || !content) {
        problem = why.empty() ? Say("The file is damaged.") : QString::fromStdString(why) + QLatin1Char('.');
        return std::nullopt;
    }
    return Instruction{std::move(*reader), std::move(*content)};
}

std::vector<PaintedBody> BodiesOf(const package::Reader& file, const std::vector<std::string>& entries, const render::Vec3f& color) {
    std::vector<PaintedBody> out;
    for (const auto& entry : entries) {
        const auto text = file.Read(entry);
        if (const auto shape = kernel::KernelAdapter::DeserializeBrep(text.value_or(std::string())); shape) {
            if (auto mesh = render::MeshOfShape(entry, shape.value)) {
                out.push_back({std::move(mesh.value), color});
            }
        }
    }
    return out;
}

/// The parts that are there after a step, with the new ones in another color.
QImage ModelPicture(const Instruction& from, int step) {
    const render::Vec3f plain{0.72F, 0.74F, 0.77F};
    const render::Vec3f added{0.95F, 0.62F, 0.15F};
    std::vector<PaintedBody> bodies;
    if (step < 0) {
        bodies = BodiesOf(from.file, from.content.shapes, plain);
    } else {
        std::vector<std::string> before;
        for (int i = 0; i < step; ++i) {
            const auto& shapes = from.content.steps[static_cast<std::size_t>(i)].shapes;
            before.insert(before.end(), shapes.begin(), shapes.end());
        }
        bodies = BodiesOf(from.file, before, plain);
        std::ranges::move(BodiesOf(from.file, from.content.steps[static_cast<std::size_t>(step)].shapes, added), std::back_inserter(bodies));
    }
    if (bodies.empty()) {
        return {};
    }
    return ShapePainter(kPicture * 2 * ShapePainter::kFiner, {1.0F, -1.0F, 0.8F}).Paint(bodies).scaled(kPicture * 2, kPicture * 2, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

QString Safe(const std::string& text) { return QString::fromStdString(text).toHtmlEscaped().replace(QLatin1Char('\n'), QLatin1String("<br>")); }

QString StepTitle(const package::InstructionStep& step, qsizetype number) {
    const QString start = Say("Step %1").arg(number);
    return step.title.empty() ? start : start + QStringLiteral(": ") + QString::fromStdString(step.title);
}

QString HeadingOf(const std::string& kind) {
    return kind == "warning" ? Say("Warning") : kind == "caution" ? Say("Caution")
                                            : kind == "check"     ? Say("Check")
                                                                  : Say("Note");
}

/// The own picture or drawing of a step
QImage AttachedPicture(const Instruction& from, const package::InstructionStep& step) {
    const auto& entry = !step.picture.empty() ? step.picture : step.drawing;
    const auto bytes = entry.empty() ? std::nullopt : from.file.Read(entry);
    if (!bytes) {
        return {};
    }
    const QByteArray data = QByteArray::fromStdString(*bytes);
    QString ignored; // The step is still worth showing.
    return !step.picture.empty() ? PictureFrom(data, {2 * kPicture, 2 * kPicture}) : PdfPage(data, step.drawingPage - 1, 2 * kPicture, ignored);
}

/// Page 0 is the overview.
QImage PageOfInstruction(const Instruction& from, int page, int size, QString& problem) {
    const auto& steps = from.content.steps;
    if (page < 0 || static_cast<std::size_t>(page) > steps.size()) {
        problem = Say("There is no such page.");
        return {};
    }
    ClosedDocument document;
    QString html;
    const auto add = [&](const QImage& picture, const char* name) {
        if (picture.isNull()) {
            return;
        }
        document.addResource(QTextDocument::ImageResource, QUrl(QLatin1String(name)), picture);
        const QSize shown = picture.size().scaled(kPicture, kPicture, Qt::KeepAspectRatio);
        html += QStringLiteral("<p align=\"center\"><img src=\"%1\" width=\"%2\" height=\"%3\"></p>").arg(QLatin1String(name)).arg(shown.width()).arg(shown.height());
    };
    if (page == 0) {
        html = QStringLiteral("<h1>%1</h1>").arg(Safe(from.content.title));
        add(ModelPicture(from, -1), "model");
        html += QStringLiteral("<ol>");
        for (const auto& step : steps) {
            html += QStringLiteral("<li>%1</li>").arg(Safe(step.title));
        }
        html += QStringLiteral("</ol>");
    } else {
        const auto& step = steps[static_cast<std::size_t>(page - 1)];
        html = QStringLiteral("<h1>%1</h1><p>%2</p>").arg(StepTitle(step, page).toHtmlEscaped(), Safe(step.text));
        for (const auto& note : step.notes) {
            html += QStringLiteral("<p><b>%1:</b> %2</p>").arg(HeadingOf(note.kind), Safe(note.text));
        }
        if (!step.needs.empty()) {
            html += QStringLiteral("<ul>");
            for (const auto& need : step.needs) {
                html += QStringLiteral("<li>%1</li>").arg(Safe(need));
            }
            html += QStringLiteral("</ul>");
        }
        add(ModelPicture(from, page - 1), "model");
        add(AttachedPicture(from, step), "attached");
    }
    document.setHtml(html);
    return Painted(document, 0, size, problem);
}

} // namespace

bool IsGuide(const QString& name) { return KindOf(name) != Kind::None; }

QImage PreviewOfGuide(const std::filesystem::path& file, int size, QString& problem, int page) {
    const Kind kind = KindOf(NameOf(file));
    page = std::max(0, page);
    if (kind == Kind::Pdf) {
        const QByteArray bytes = BytesOf(file, problem);
        return problem.isEmpty() ? PdfPage(bytes, page, size, problem) : QImage();
    }
    if (kind == Kind::Instruction) {
        const auto instruction = OpenInstruction(file, problem);
        return instruction ? PageOfInstruction(*instruction, page, size, problem) : QImage();
    }
    ClosedDocument document;
    return Fill(document, file, kind, problem) ? Painted(document, page, size, problem) : QImage();
}

QStringList GuidePages(const std::filesystem::path& file) {
    const Kind kind = KindOf(NameOf(file));
    QString problem;
    QStringList names;
    if (kind == Kind::Instruction) {
        if (const auto instruction = OpenInstruction(file, problem)) {
            names << Say("Overview");
            for (const auto& step : instruction->content.steps) {
                names << StepTitle(step, names.size());
            }
        }
        return names;
    }
    int count = 0;
    if (kind == Kind::Pdf) {
        const QByteArray bytes = BytesOf(file, problem);
        count = problem.isEmpty() ? PdfPageCount(bytes, problem) : 0;
    } else if (ClosedDocument document; Fill(document, file, kind, problem)) {
        Lay(document);
        count = document.pageCount();
    }
    for (int i = 1; i <= std::min(count, kMostPages); ++i) {
        names << Say("Page %1").arg(i);
    }
    return names;
}

} // namespace spark3d::ui::desktop
