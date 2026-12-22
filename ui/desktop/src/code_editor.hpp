#pragma once

#include <QPlainTextEdit>
#include <QStringList>

class QSyntaxHighlighter;

namespace spark3d::ui::desktop {

/// Text editor for rules and scripts, with line numbers and colors.
class CodeEditor final : public QPlainTextEdit {
public:
    /// `keywords` are the words of the language, `functions` those that SPARK3D adds.
    CodeEditor(const QStringList& keywords, const QStringList& functions, QWidget* parent);

    /// Names of the document, such as its parameters.
    void SetNames(const QStringList& names);
    /// Puts the cursor into this line, counted from 1.
    void GoToLine(int line);

protected:
    void resizeEvent(QResizeEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    class NumberArea;
    class Colors;
    void PaintNumbers(QPaintEvent* event);
    void PlaceNumbers();

    NumberArea* numbers_ = nullptr;
    Colors* colors_ = nullptr;
};

} // namespace spark3d::ui::desktop
