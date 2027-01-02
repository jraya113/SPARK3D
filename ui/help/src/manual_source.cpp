#include "manual_source.hpp"

#include "spark3d/package/instruction_program.hpp"

#include <QFile>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>

namespace spark3d::ui::help {

namespace {

QString ReadPage(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly | QIODevice::Text) ? QString::fromUtf8(file.readAll()).remove(QLatin1Char('\r')) : QString();
}

QString ReadOwnPage(const char* name) { return ReadPage(QStringLiteral(":/spark3d/ui/help/") + QLatin1String(name)); }

/// "{instructor}" is the name of the program for work instructions, "{app}" that of the running one, and "{either:A|B}" is B in Spark Vault and A in the others, which have the same
/// window.
QString ForProgram(QString text, Program program) {
    text.replace(QLatin1String("{instructor}"), QLatin1String(package::kInstructionProgram));
    static const QRegularExpression kEither(QStringLiteral("\\{either:([^|{}]*)\\|([^{}]*)\\}"));
    text.replace(kEither, program == Program::SparkVault ? QStringLiteral("\\2") : QStringLiteral("\\1"));
    text.replace(QLatin1String("{designer}"), QLatin1String("Spark Designer")); // Also where the wording names another program
    return text.replace(QLatin1String("{app}"), program == Program::Spark3d ? QStringLiteral("Spark Designer") : ProgramName());
}

/// The heading with this id and what follows it, up to the next heading. A whole chapter goes up to the next heading of
/// its level.
QString Section(const QString& manual, const QString& id, bool whole = false) {
    const QRegularExpression heading(QStringLiteral("^#{2,4} [^\\n]*\\{#(?:[^}\\n]* )?%1[ }][^\\n]*$").arg(QRegularExpression::escape(id)),
                                     QRegularExpression::MultilineOption);
    const auto found = heading.match(manual);
    if (!found.hasMatch()) {
        qWarning("The manual has no section %s", qPrintable(id));
        return {};
    }
    const auto level = whole ? found.captured().indexOf(QLatin1Char(' ')) : 4;
    const QRegularExpression following(QStringLiteral("^#{1,%1} ").arg(level), QRegularExpression::MultilineOption);
    const auto next = following.match(manual, found.capturedEnd());
    return manual.sliced(found.capturedStart(), (next.hasMatch() ? next.capturedStart() : manual.size()) - found.capturedStart()).trimmed();
}

/// The sections with these ids. "-id" takes a section out of the one before it.
QStringList Sections(const QString& manual, const QStringList& ids, bool whole) {
    QStringList out;
    for (const auto& id : ids) {
        if (!id.startsWith(QLatin1Char('-'))) {
            out << Section(manual, id, whole);
        } else if (const QString section = Section(manual, id.sliced(1), true); !section.isEmpty() && !out.isEmpty()) {
            out.last().remove(section);
        }
    }
    return out;
}

/// Links to chapters that only the other manual has become plain words.
QString WithoutLostLinks(const QString& text) {
    static const QRegularExpression kIds(QStringLiteral("^#{1,4} [^\\n]*\\{#([^}\\n]+)\\}$"), QRegularExpression::MultilineOption);
    static const QRegularExpression kLink(QStringLiteral("\\[([^\\]\\n]+)\\]\\(#([^)\\n]+)\\)"));
    QSet<QString> ids;
    for (auto it = kIds.globalMatch(text); it.hasNext();) {
        for (const auto& id : it.next().captured(1).split(QLatin1Char(' '))) {
            ids.insert(id);
        }
    }
    QString out;
    qsizetype done = 0;
    for (auto it = kLink.globalMatch(text); it.hasNext();) {
        const auto link = it.next();
        if (!ids.contains(link.captured(2))) {
            out += QStringView(text).sliced(done, link.capturedStart() - done);
            out += link.captured(1);
            done = link.capturedEnd();
        }
    }
    return out + QStringView(text).sliced(done);
}

} // namespace

QString ManualSource(Program program) {
    const QString manual = ReadOwnPage("manual.md");
    if (program == Program::Spark3d) {
        return ForProgram(manual, program);
    }
    static const QRegularExpression kInclude(QStringLiteral("^\\{(include|chapter) ([^}]+)\\}$"));
    const auto wording = program == Program::Other ? CurrentFacts().wording : nullptr;
    QStringList lines;
    const QString page = program == Program::SparkVault ? ReadOwnPage("vault_manual.md") : ReadPage(CurrentFacts().manual);
    for (const auto& line : page.split(QLatin1Char('\n'))) {
        const auto include = kInclude.match(line);
        if (!include.hasMatch()) {
            lines << line;
            continue;
        }
        const bool whole = include.captured(1) == QLatin1String("chapter");
        for (const auto& text : Sections(manual, include.captured(2).split(QLatin1Char(' '), Qt::SkipEmptyParts), whole)) {
            lines << (wording ? wording(text) : text) << QString();
        }
    }
    return WithoutLostLinks(ForProgram(lines.join(QLatin1Char('\n')), program));
}

} // namespace spark3d::ui::help
