#include "spark3d/ui/help/manual_question.hpp"

#include "spark3d/ui/help/manual.hpp"

#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <vector>

namespace spark3d::ui::help {

namespace {

constexpr double kTitleWeight = 6.0;
constexpr double kChapterWeight = 3.0; // "Bend sheet metal" is about Bend in the chapter Sheet Metal.
constexpr double kSummaryWeight = 2.5;
constexpr double kBodyWeight = 0.6;
constexpr double kWholeTitleWeight = 5.0;
constexpr int kMostRepeats = 4;     // More mentions of a word do not make a section fit better.
constexpr double kLeastShare = 0.4; // Of the question, by weight, that a section must speak of
constexpr double kOtherShare = 0.55; // Of the best score, for the sections that are named too
constexpr int kMostOthers = 3;

/// The same form for "extrude", "extrudes", "extruded" and "extruding".
QString Stem(QString word) {
    for (const char* ending : {"ing", "ed", "es", "s"}) {
        const QLatin1String end(ending);
        constexpr int kShortest = 3;
        if (word.endsWith(end) && word.size() - end.size() >= kShortest && !word.endsWith(QLatin1String("ss"))) {
            word.chop(end.size());
            break;
        }
    }
    if (word.size() > 3 && word.endsWith(QLatin1Char('e'))) {
        word.chop(1);
    }
    if (word.size() > 3 && word.back() == word[word.size() - 2]) {
        word.chop(1);
    }
    return word;
}

QStringList Words(const QString& text) {
    static const QRegularExpression kApart(QStringLiteral("[^\\p{L}\\p{N}]+"));
    QStringList words;
    for (const auto& word : text.toLower().remove(QLatin1Char('\'')).remove(QChar(0x2019)).split(kApart, Qt::SkipEmptyParts)) {
        words << word;
    }
    return words;
}

/// Words that say nothing about the subject.
const QSet<QString>& Fillers() {
    static const QSet<QString> kFillers = [] {
        const auto words = QStringLiteral(
            "a about actually am an and any are as at be been by can cant command could did do does doesnt doing dont "
            "explain find for from function functions get give go goes going guide had happen happens has have hello help here "
            "hey hi how i id if im in into is isnt it its just know let lets like look make makes making manual may me mean "
            "means might more my need needs of off ok okay on one or our out please section should show so some something "
            "spark spark3d tell than thanks that thats the their them then there these they thing this those to tool um uh us "
            "use used user uses using very want wanted was way we what whats when where wheres which who why will with work "
            "works would you your button icon feature option describe instruction instructions question possible able "
            "best right now again also every example create add put set up run two new").split(QLatin1Char(' '));
        return QSet<QString>(words.cbegin(), words.cend());
    }();
    return kFillers;
}

/// Words for the same thing, and what the recognizer tends to hear instead of a command.
const QHash<QString, QStringList>& OtherWords() {
    static const QHash<QString, QStringList> kOthers = [] {
        QHash<QString, QStringList> out;
        const auto add = [&out](const char* said, const char* meant) {
            for (const auto& word : QString::fromLatin1(meant).split(QLatin1Char(' '))) {
                out[Stem(QString::fromLatin1(said))] << Stem(word);
            }
        };
        add("round", "fillet");
        add("rounded", "fillet");
        add("bevel", "chamfer");
        add("champfer", "chamfer");
        add("chamber", "chamfer");
        add("extrusion", "extrude");
        add("extrude", "extrusion");
        add("hollow", "shell");
        add("drill", "hole");
        add("tap", "thread hole");
        add("blueprint", "drawing");
        add("spin", "revolve");
        add("lathe", "revolve");
        add("duplicate", "copy pattern");
        add("join", "combine");
        add("merge", "combine");
        add("subtract", "combine cut");
        add("rotate", "turn orbit");
        add("turn", "orbit");
        add("deep", "depth");
        add("resize", "scale");
        add("enlarge", "scale");
        add("measurement", "measure dimension");
        add("distance", "measure dimension");
        add("copies", "pattern copy");
        add("circle", "circular");
        add("analysis", "study simulate");
        add("analyze", "study simulate");
        add("simulation", "study simulate");
        add("photo", "render");
        add("picture", "render");
        add("cog", "gear");
        add("screw", "bolted fastener");
        add("bolt", "bolted fastener");
        add("shortcut", "keyboard");
        add("weight", "mass material");
        add("stl", "export print");
        return out;
    }();
    return kOthers;
}

/// The words of every section, prepared once.
class Index {
public:
    struct Entry {
        const Topic* topic = nullptr;
        QSet<QString> title;
        QSet<QString> chapter;
        QSet<QString> summary;
        QHash<QString, int> body;
        qsizetype titleWords = 0; // With the fillers
    };

    static const Index& Instance() {
        static const Index index;
        return index;
    }

    [[nodiscard]] const std::vector<Entry>& Entries() const noexcept { return entries_; }
    [[nodiscard]] bool Knows(const QString& stem) const { return sections_.contains(stem); }

    /// Rare words say more about the subject than common ones.
    [[nodiscard]] double WeightOf(const QString& stem) const {
        if (!sections_.contains(stem)) {
            constexpr double kUnknown = 1.5; // A name or a word that was misheard. The rest of the question may still do.
            return kUnknown;
        }
        return std::log(1.0 + static_cast<double>(entries_.size()) / (1.0 + sections_.value(stem)));
    }

private:
    Index() {
        QSet<QString> chapter;
        for (const auto& topic : Manual::Instance().Topics()) {
            // These mention everything, but explain nothing.
            if (topic.level == 1 || topic.ids.contains(QStringLiteral("whats-new"))) {
                continue;
            }
            Entry entry;
            entry.topic = &topic;
            for (const auto& word : Words(topic.title)) {
                ++entry.titleWords;
                if (!Fillers().contains(word)) {
                    entry.title.insert(Stem(word));
                }
            }
            constexpr int kChapterLevel = 2;
            if (topic.level == kChapterLevel) {
                chapter = entry.title;
                chapter.remove(Stem(QStringLiteral("tab")));
            }
            entry.chapter = chapter;
            for (const auto& word : Words(topic.summary)) {
                entry.summary.insert(Stem(word));
            }
            for (const auto& word : Words(topic.text)) {
                ++entry.body[Stem(word)];
            }
            for (auto word = entry.body.keyBegin(); word != entry.body.keyEnd(); ++word) {
                ++sections_[*word];
            }
            entries_.push_back(std::move(entry));
        }
    }

    std::vector<Entry> entries_;
    QHash<QString, int> sections_; // How many sections have the word
};

double Match(const Index::Entry& entry, const QString& stem) {
    double score = 0.0;
    if (entry.title.contains(stem)) {
        score += kTitleWeight;
    } else if (entry.chapter.contains(stem)) {
        score += kChapterWeight;
    }
    if (entry.summary.contains(stem)) {
        score += kSummaryWeight;
    }
    return score + kBodyWeight * std::min(kMostRepeats, entry.body.value(stem));
}

struct Scored {
    const Topic* topic = nullptr;
    double score = 0.0;
    bool named = false; // The question has a word of the title
};

/// Sections for a touchscreen or phone answer only questions about those.
double PlaceFactor(const Topic& topic, const QSet<QString>& asked, const QString& about) {
    const auto& id = topic.ids.first();
    if (!id.startsWith(QLatin1String("tablet")) && !id.startsWith(QLatin1String("phone"))) {
        return 1.0;
    }
    for (const char* word : {"tablet", "touch", "finger", "phone", "android", "pen"}) {
        if (asked.contains(Stem(QString::fromLatin1(word)))) {
            return 1.0;
        }
    }
    constexpr double kElsewhere = 0.4;
    return about.startsWith(QLatin1String("tablet")) ? 1.0 : kElsewhere;
}

} // namespace

namespace {

void ScoreEntries(const Index& index, const QStringList& stems, double whole, const Topic* here, bool points,
                  const QSet<QString>& meant, const QSet<QString>& asked, const QString& about, std::vector<Scored>& found) {
    for (const auto& entry : index.Entries()) {
        double score = 0.0;
        double spokenOf = 0.0;
        qsizetype wordsFound = 0;
        for (const auto& stem : stems) {
            double match = Match(entry, stem);
            for (const auto& other : OtherWords().value(stem)) {
                constexpr double kNotTheSameWord = 0.8;
                match = std::max(match, kNotTheSameWord * Match(entry, other));
            }
            if (match > 0.0) {
                score += match * index.WeightOf(stem);
                spokenOf += index.WeightOf(stem);
                ++wordsFound;
            }
        }
        const double share = spokenOf / whole;
        const bool isHere = here && entry.topic == here;
        // "How does this work with a thin wall?" is about the command on show, whatever else it names.
        const bool fits = share >= kLeastShare && 2 * wordsFound >= stems.size();
        if (score <= 0.0 || (!fits && !(isHere && points))) {
            continue;
        }
        if (!entry.title.isEmpty() && std::all_of(entry.title.cbegin(), entry.title.cend(), [&](const QString& stem) { return meant.contains(stem); })) {
            for (const auto& stem : entry.title) {
                score += kWholeTitleWeight * index.WeightOf(stem);
            }
        }
        // "Drawing" fits better than "From Drawing", and a command better than a chapter about it.
        const auto matched = std::count_if(entry.title.cbegin(), entry.title.cend(), [&](const QString& stem) { return meant.contains(stem); });
        constexpr double kExtraWord = 0.12;
        score /= 1.0 + kExtraWord * static_cast<double>(entry.titleWords - matched);
        constexpr int kCommandLevel = 4;
        constexpr double kChapter = 0.85;
        score *= entry.topic->level == kCommandLevel ? 1.0 : kChapter;
        score *= share * PlaceFactor(*entry.topic, asked, about);
        if (isHere) {
            constexpr double kPointedAt = 8.0;
            constexpr double kOnShow = 3.0;
            score *= points ? kPointedAt : kOnShow;
        }
        found.push_back({entry.topic, score, matched > 0});
    }
}

} // namespace

ManualAnswer AnswerQuestion(const QString& question, const QString& about) {
    ManualAnswer answer;
    static const QRegularExpression kOpen(
        QStringLiteral("\\b(open|show|see|read|view|go to|take me|bring up|bring me|launch|display|find)\\b.*\\bmanual\\b|^\\W*(the )?(user )?manual\\W*$"),
        QRegularExpression::CaseInsensitiveOption);
    answer.openManual = kOpen.match(question).hasMatch();

    static const QSet<QString> kCommands{QStringLiteral("open"), QStringLiteral("see"), QStringLiteral("read"), QStringLiteral("view"), QStringLiteral("take"),
                                         QStringLiteral("bring"), QStringLiteral("up"), QStringLiteral("launch"), QStringLiteral("display")};
    static const QSet<QString> kPointers{QStringLiteral("this"), QStringLiteral("it"), QStringLiteral("that"), QStringLiteral("here"), QStringLiteral("its")};
    QString said = question.toLower();
    // The recognizer writes a fillet in many ways.
    static const QRegularExpression kFillet(QStringLiteral("\\b(fill it|fillit|fillate|phill?ip|philet|fill?(\\x{e9}|e\\x{301}|ay|ey|et)(?=s?\\b))"), QRegularExpression::UseUnicodePropertiesOption);
    said.replace(kFillet, QStringLiteral("fillet"));
    const auto& index = Index::Instance();
    bool points = false;
    QStringList stems;
    for (const auto& word : Words(said)) {
        points = points || kPointers.contains(word);
        const QString stem = Stem(word);
        if (!Fillers().contains(word) && !(answer.openManual && kCommands.contains(word)) && !stems.contains(stem)) {
            stems << stem;
        }
    }

    const auto* here = about.isEmpty() ? nullptr : Manual::Instance().Find(about);
    if (stems.isEmpty()) {
        answer.topic = here;
        return answer;
    }

    double whole = 0.0;
    for (const auto& stem : stems) {
        whole += index.WeightOf(stem);
    }
    const QSet<QString> asked(stems.cbegin(), stems.cend());
    QSet<QString> meant = asked;
    for (const auto& stem : stems) {
        for (const auto& other : OtherWords().value(stem)) {
            meant.insert(other);
        }
    }
    std::vector<Scored> found;
    ScoreEntries(index, stems, whole, here, points, meant, asked, about, found);
    std::stable_sort(found.begin(), found.end(), [](const Scored& a, const Scored& b) { return a.score > b.score; });
    if (found.empty()) {
        answer.topic = points ? here : nullptr;
        return answer;
    }
    if (points && here && !found.front().named) {
        std::erase_if(found, [here](const Scored& each) { return each.topic == here; });
        constexpr double kFirst = 1.0;
        found.insert(found.begin(), {here, found.empty() ? kFirst : found.front().score, false});
    }
    answer.topic = found.front().topic;
    for (std::size_t i = 1; i < found.size() && answer.others.size() < kMostOthers; ++i) {
        if (found[i].score >= kOtherShare * found.front().score) {
            answer.others << found[i].topic;
        }
    }
    if (points && here && here != answer.topic && !answer.others.contains(here)) {
        answer.others.prepend(here);
    }
    return answer;
}

} // namespace spark3d::ui::help
