#include "code_editor.hpp"

#include "theme.hpp"

#include <QFontDatabase>
#include <QKeyEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QSet>
#include <QSyntaxHighlighter>
#include <QTextBlock>

namespace spark3d::ui::desktop {

namespace {

constexpr int kSpacesPerTab = 4;

QSet<QString> LowerCase(const QStringList& words) {
    QSet<QString> out;
    for (const auto& word : words) {
        out.insert(word.toLower());
    }
    return out;
}

} // namespace

class CodeEditor::NumberArea final : public QWidget {
public:
    explicit NumberArea(CodeEditor* editor) : QWidget(editor), editor_(editor) {}

protected:
    void paintEvent(QPaintEvent* event) override { editor_->PaintNumbers(event); }

private:
    CodeEditor* editor_;
};

class CodeEditor::Colors final : public QSyntaxHighlighter {
public:
    Colors(QTextDocument* text, const QStringList& keywords, const QStringList& functions)
        : QSyntaxHighlighter(text), keywords_(LowerCase(keywords)), functions_(LowerCase(functions)) {}

    void SetNames(const QStringList& names) {
        names_ = LowerCase(names);
        rehighlight();
    }

protected:
    void highlightBlock(const QString& line) override {
        const bool dark = CurrentTheme().dark;
        const auto color = [&](const QString& onLight, const QString& onDark) { return QColor(dark ? onDark : onLight); };
        static const QRegularExpression kParts(
            QStringLiteral("(//.*$|/\\*.*?(?:\\*/|$)|\\(\\*.*?(?:\\*\\)|$))|('(?:[^'\\\\]|\\\\.)*'?|\"(?:[^\"\\\\]|\\\\.)*\"?|`[^`]*`?)|"
                           "(\\b\\d+(?:\\.\\d+)?(?:[eE][+-]?\\d+)?\\b)|([A-Za-z_][A-Za-z_0-9]*)"));
        const QColor remark = color(QStringLiteral("#4b7a43"), QStringLiteral("#7fb573"));
        int start = 0;
        setCurrentBlockState(0);
        if (previousBlockState() == 1) { // Inside a remark of several lines
            const auto end = line.indexOf(QLatin1String("*/"));
            setFormat(0, end < 0 ? static_cast<int>(line.size()) : static_cast<int>(end) + 2, remark);
            if (end < 0) {
                setCurrentBlockState(1);
                return;
            }
            start = static_cast<int>(end) + 2;
        }
        for (auto it = kParts.globalMatch(line, start); it.hasNext();) {
            const auto part = it.next();
            const int at = static_cast<int>(part.capturedStart());
            const int length = static_cast<int>(part.capturedLength());
            if (part.hasCaptured(1)) {
                setFormat(at, length, remark);
                if (part.capturedView(1).startsWith(QLatin1String("/*")) && !part.capturedView(1).endsWith(QLatin1String("*/"))) {
                    setCurrentBlockState(1);
                }
            } else if (part.hasCaptured(2)) {
                setFormat(at, length, color(QStringLiteral("#a3341f"), QStringLiteral("#e0956f")));
            } else if (part.hasCaptured(3)) {
                setFormat(at, length, color(QStringLiteral("#7a4a00"), QStringLiteral("#d9b26a")));
            } else {
                const QString word = part.captured(4).toLower();
                if (keywords_.contains(word)) {
                    setFormat(at, length, color(QStringLiteral("#7b2fa8"), QStringLiteral("#c792ea")));
                } else if (functions_.contains(word)) {
                    setFormat(at, length, color(QStringLiteral("#0b6e75"), QStringLiteral("#5fc9d1")));
                } else if (names_.contains(word)) {
                    setFormat(at, length, CurrentTheme().accent);
                }
            }
        }
    }

private:
    QSet<QString> keywords_;
    QSet<QString> functions_;
    QSet<QString> names_;
};

CodeEditor::CodeEditor(const QStringList& keywords, const QStringList& functions, QWidget* parent)
    : QPlainTextEdit(parent), numbers_(new NumberArea(this)), colors_(new Colors(document(), keywords, functions)) {
    setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    setLineWrapMode(NoWrap);
    setTabStopDistance(kSpacesPerTab * fontMetrics().horizontalAdvance(QLatin1Char(' ')));
    connect(this, &QPlainTextEdit::blockCountChanged, this, [this]() { PlaceNumbers(); });
    connect(this, &QPlainTextEdit::updateRequest, this, [this](const QRect& area, int moved) {
        if (moved != 0) {
            numbers_->scroll(0, moved);
        } else {
            numbers_->update(0, area.y(), numbers_->width(), area.height());
        }
    });
    PlaceNumbers();
}

void CodeEditor::SetNames(const QStringList& names) {
    colors_->SetNames(names);
}

void CodeEditor::GoToLine(int line) {
    const auto block = document()->findBlockByNumber(line - 1);
    if (block.isValid()) {
        setTextCursor(QTextCursor(block));
        setFocus();
    }
}

void CodeEditor::PlaceNumbers() {
    const int digits = static_cast<int>(QString::number(qMax(99, blockCount())).size());
    const int width = fontMetrics().horizontalAdvance(QLatin1Char('9')) * digits + 12;
    setViewportMargins(width, 0, 0, 0);
    const QRect inside = contentsRect();
    numbers_->setGeometry(inside.left(), inside.top(), width, inside.height());
}

void CodeEditor::resizeEvent(QResizeEvent* event) {
    QPlainTextEdit::resizeEvent(event);
    PlaceNumbers();
}

void CodeEditor::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Tab && event->modifiers() == Qt::NoModifier) {
        insertPlainText(QString(kSpacesPerTab, QLatin1Char(' ')));
        return;
    }
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && event->modifiers() == Qt::NoModifier) {
        // The new line starts below the text of this one.
        const QString line = textCursor().block().text();
        qsizetype indent = 0;
        while (indent < line.size() && line[indent] == QLatin1Char(' ')) {
            ++indent;
        }
        insertPlainText(QLatin1Char('\n') + QString(indent, QLatin1Char(' ')));
        ensureCursorVisible();
        return;
    }
    QPlainTextEdit::keyPressEvent(event);
}

void CodeEditor::PaintNumbers(QPaintEvent* event) {
    QPainter painter(numbers_);
    painter.fillRect(event->rect(), CurrentTheme().surface);
    painter.setPen(CurrentTheme().faintText);
    painter.setFont(font());
    auto block = firstVisibleBlock();
    double top = blockBoundingGeometry(block).translated(contentOffset()).top();
    while (block.isValid() && top <= event->rect().bottom()) {
        const double height = blockBoundingRect(block).height();
        if (block.isVisible()) {
            painter.drawText(QRectF(0.0, top, numbers_->width() - 6.0, height), Qt::AlignRight | Qt::AlignVCenter,
                             QString::number(block.blockNumber() + 1));
        }
        top += height;
        block = block.next();
    }
}

} // namespace spark3d::ui::desktop
