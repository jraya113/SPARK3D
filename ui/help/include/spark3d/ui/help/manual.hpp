#pragma once

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

namespace spark3d::ui::help {

/// One heading of the manual and the text up to the next heading.
struct Topic {
    QStringList ids; // Never empty. The first one names the topic, the others lead to it.
    QString title;
    QString icon;     // Only commands have one
    QString shortcut; // From the command registry, as people read it
    QString summary;  // The first paragraph of a command, as Markdown. The pop-ups show it.
    QString text;     // Title and text in lower case, for the search
    QString body;     // The text as Markdown, without the heading
    int level = 1;    // 1 is the title of the manual, 4 a command
};

/// The user manual that is built into the program. manual/manual.md is its only source: the window
/// shows all of it, and the pop-ups show the first paragraph of a command.
class Manual {
public:
    static const Manual& Instance();

    /// Every heading, in reading order.
    [[nodiscard]] const QList<Topic>& Topics() const noexcept { return topics_; }

    /// The topic with this id: a button's object name, a command id or a link target. Null if there is none.
    [[nodiscard]] const Topic* Find(const QString& id) const;

    /// The whole manual without the ids in its headings, and with the shortcuts filled in.
    [[nodiscard]] const QString& Markdown() const noexcept { return markdown_; }

private:
    Manual();

    QList<Topic> topics_;
    QHash<QString, qsizetype> byId_;
    QString markdown_;
};

/// `markdown` as HTML for a label.
[[nodiscard]] QString ToHtml(const QString& markdown);

} // namespace spark3d::ui::help
