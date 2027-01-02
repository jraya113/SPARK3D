#include "annotation_rule_store.hpp"

#include "settings.hpp"

#include <QCoreApplication>
#include <QStringList>

#include <algorithm>

namespace spark3d::ui::desktop {

namespace {

constexpr const char* kRulesKey = "annotations/rules";
constexpr const char* kCompanyKey = "annotations/companyRules";
constexpr const char* kVaultKey = "annotations/companyVault";
constexpr const char* kLastKey = "annotations/lastRules";

/// As they are kept, without those with this name. A text that cannot be read, such as from a newer version, stays.
QStringList KeptWithout(const std::string& name) {
    auto texts = Settings().value(QLatin1String(kRulesKey)).toStringList();
    texts.removeIf([&](const QString& text) {
        const auto read = mbd::ParseRules(text.toStdString());
        return read && read.value.name == name;
    });
    return texts;
}

/// The sets under this key that can be read, by name
std::vector<mbd::RuleSet> ReadFrom(const char* key) {
    std::vector<mbd::RuleSet> out;
    for (const auto& text : Settings().value(QLatin1String(key)).toStringList()) {
        if (auto read = mbd::ParseRules(text.toStdString())) {
            out.push_back(std::move(read.value));
        }
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return QString::localeAwareCompare(QString::fromStdString(a.name), QString::fromStdString(b.name)) < 0; });
    return out;
}

bool Has(const std::vector<mbd::RuleSet>& sets, const std::string& name) {
    return std::any_of(sets.begin(), sets.end(), [&](const auto& each) { return each.name == name; });
}

} // namespace

std::vector<mbd::RuleSet> KnownRules() {
    auto out = mbd::BuiltInRules();
    for (const char* key : {kCompanyKey, kRulesKey}) {
        for (auto& each : ReadFrom(key)) {
            if (!Has(out, each.name)) {
                out.push_back(std::move(each));
            }
        }
    }
    return out;
}

std::vector<mbd::RuleSet> CompanyRules() { return ReadFrom(kCompanyKey); }

QString CompanyVault() { return Settings().value(QLatin1String(kVaultKey)).toString(); }

void KeepCompanyRules(const QString& vault, const std::vector<std::string>& texts) {
    QStringList kept;
    for (const auto& text : texts) {
        kept << QString::fromStdString(text);
    }
    if (kept == Settings().value(QLatin1String(kCompanyKey)).toStringList() && vault == CompanyVault()) {
        return;
    }
    const auto before = KnownRules();
    Settings().setValue(QLatin1String(kCompanyKey), kept);
    Settings().setValue(QLatin1String(kVaultKey), vault);
    const auto shared = CompanyRules();
    for (auto& own : ReadFrom(kRulesKey)) {
        const auto same = std::find_if(shared.begin(), shared.end(), [&](const auto& each) { return each.name == own.name; });
        if (same == shared.end()) {
            continue;
        }
        ForgetRules(own.name);
        if (mbd::VersionOf(*same) != mbd::VersionOf(own)) {
            auto taken = before;
            taken.insert(taken.end(), shared.begin(), shared.end());
            own.name = FreeName(own.name, taken);
            RememberRules(own);
        }
    }
}

std::string FreeName(const std::string& name, const std::vector<mbd::RuleSet>& taken) {
    const QString own = QCoreApplication::translate("AnnotationRulesDialog", "%1, own").arg(QString::fromStdString(name));
    std::string out = own.toStdString();
    for (int i = 2; Has(taken, out); ++i) {
        out = own.toStdString() + " " + std::to_string(i);
    }
    return out;
}

QString NewsOfRules(const mbd::AnnotationSet& set) {
    if (set.rules.empty()) {
        return {};
    }
    const QString name = QString::fromStdString(set.rules);
    const auto known = KnownRules();
    const auto it = std::find_if(known.begin(), known.end(), [&](const auto& each) { return each.name == set.rules; });
    if (it == known.end()) {
        return QCoreApplication::translate("AnnotationCommands", "The rules of this document, %1, are not on this computer.").arg(name);
    }
    return mbd::IsOutOfDate(set, *it)
               ? QCoreApplication::translate("AnnotationCommands", "The rules %1 have changed since this document was annotated by them. Annotate by Rules shows what is different.").arg(name)
               : QString();
}

bool AreBuiltIn(const std::string& name) {
    return Has(mbd::BuiltInRules(), name);
}

void RememberRules(const mbd::RuleSet& rules) {
    auto texts = KeptWithout(rules.name);
    texts << QString::fromStdString(mbd::Serialize(rules));
    Settings().setValue(QLatin1String(kRulesKey), texts);
}

void ForgetRules(const std::string& name) { Settings().setValue(QLatin1String(kRulesKey), KeptWithout(name)); }

QString LastRules() { return Settings().value(QLatin1String(kLastKey)).toString(); }

void SetLastRules(const std::string& name) { Settings().setValue(QLatin1String(kLastKey), QString::fromStdString(name)); }

} // namespace spark3d::ui::desktop
