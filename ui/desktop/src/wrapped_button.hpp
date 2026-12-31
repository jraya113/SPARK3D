#pragma once

#include <QHBoxLayout>
#include <QLabel>
#include <QToolButton>

namespace spark3d::ui::desktop {

/// A flat button whose text goes on in the next line instead of being cut off. The mark, if any, stands before it.
class WrappedButton final : public QToolButton {
public:
    WrappedButton(const QString& mark, const QString& text, bool isBold, QWidget* parent) : QToolButton(parent) {
        auto* row = new QHBoxLayout(this);
        row->setContentsMargins(4, 3, 4, 3);
        row->setSpacing(6);
        const auto add = [&](const QString& words, int stretch) {
            auto* label = new QLabel(words, this);
            label->setTextFormat(Qt::PlainText);
            label->setAttribute(Qt::WA_TransparentForMouseEvents);
            if (isBold) {
                auto bold = label->font();
                bold.setBold(true);
                label->setFont(bold);
            }
            row->addWidget(label, stretch, Qt::AlignTop);
            return label;
        };
        if (!mark.isEmpty()) {
            add(mark, 0)->setFixedWidth(fontMetrics().horizontalAdvance(QStringLiteral("MM")));
        }
        add(text, 1)->setWordWrap(true);
        setAccessibleName(text);
        setAutoRaise(true);
        QSizePolicy policy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        policy.setHeightForWidth(true);
        setSizePolicy(policy);
    }

    [[nodiscard]] QSize sizeHint() const override { return layout()->totalSizeHint(); }
    [[nodiscard]] QSize minimumSizeHint() const override { return {0, 0}; }
    [[nodiscard]] bool hasHeightForWidth() const override { return true; }
    [[nodiscard]] int heightForWidth(int width) const override { return layout()->totalHeightForWidth(width); }
};

} // namespace spark3d::ui::desktop
