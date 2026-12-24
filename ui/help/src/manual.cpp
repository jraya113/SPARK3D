#include "spark3d/ui/help/manual.hpp"

#include "spark3d/ui/shell/command_registry.hpp"

#include <QFile>
#include <QRegularExpression>

// Q_INIT_RESOURCE declares a global symbol, so it must be expanded outside every namespace.
static void InitHelpResources() {
    Q_INIT_RESOURCE(help_resources);
}

namespace spark3d::ui::help {

namespace {

constexpr int kCommandLevel = 4;

QString ShortcutOf(const QStringList& ids) {
    for (const auto& id : ids) {
        const auto* command = shell::CommandRegistry::Instance().FindById(id.toStdString());
        if (command && !command->shortcut.empty()) {
            return QString::fromStdString(command->shortcut);
        }
    }
    return {};
}

} // namespace

const Manual& Manual::Instance() {
    static const Manual manual;
    return manual;
}

Manual::Manual() {
    InitHelpResources();
    QFile file(QStringLiteral(":/spark3d/ui/help/manual.md"));
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return;
    }
    // "#### Extrude {#extrudeButton model.extrude icon=extrude}"
    static const QRegularExpression kHeading(QStringLiteral("^(#{1,4}) (.+?)(?: \\{#([^}]+)\\})?$"));
    bool inSummary = false;
    for (const auto& line : QString::fromUtf8(file.readAll()).remove(QLatin1Char('\r')).split(QLatin1Char('\n'))) {
        const auto heading = kHeading.match(line);
        if (heading.hasMatch()) {
            Topic topic;
            topic.level = static_cast<int>(heading.capturedLength(1));
            topic.title = heading.captured(2);
            for (const auto& part : heading.captured(3).split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
                if (part.startsWith(QLatin1String("icon="))) {
                    topic.icon = part.sliced(5);
                } else {
                    topic.ids << part;
                }
            }
            if (topic.ids.isEmpty()) {
                topic.ids << QStringLiteral("section-%1").arg(topics_.size());
            }
            topic.shortcut = ShortcutOf(topic.ids);
            topic.text = topic.title.toLower() + QLatin1Char('\n');
            for (const auto& id : topic.ids) {
                byId_.insert(id, topics_.size());
            }
            inSummary = topic.level == kCommandLevel;
            topics_ << topic;
            markdown_ += heading.captured(1) + QLatin1Char(' ') + topic.title + QLatin1Char('\n');
            continue;
        }
        markdown_ += line + QLatin1Char('\n');
        if (topics_.isEmpty()) {
            continue;
        }
        Topic& topic = topics_.last();
        topic.text += line.toLower() + QLatin1Char('\n');
        topic.body += line + QLatin1Char('\n');
        if (inSummary && !line.isEmpty()) {
            topic.summary = line;
            inSummary = false;
            if (!topic.shortcut.isEmpty()) {
                markdown_ += QStringLiteral("\nShortcut: **%1**\n").arg(topic.shortcut);
            }
        }
    }
}

const Topic* Manual::Find(const QString& id) const {
    const auto found = byId_.constFind(id);
    return found == byId_.cend() ? nullptr : &topics_[*found];
}

QString ToHtml(const QString& markdown) {
    // Summaries only use bold, code and links. A QTextDocument would add fonts and margins.
    static const QRegularExpression kBold(QStringLiteral("\\*\\*(.+?)\\*\\*"));
    static const QRegularExpression kCode(QStringLiteral("`(.+?)`"));
    static const QRegularExpression kLink(QStringLiteral("\\[(.+?)\\]\\(.+?\\)"));
    return markdown.toHtmlEscaped()
        .replace(kBold, QStringLiteral("<b>\\1</b>"))
        .replace(kCode, QStringLiteral("<code>\\1</code>"))
        .replace(kLink, QStringLiteral("\\1"));
}

} // namespace spark3d::ui::help
