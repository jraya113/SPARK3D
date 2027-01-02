#include "annotation_rule_store.hpp"

#include "settings.hpp"

#include <QStringList>

#include <algorithm>

namespace spark3d::ui::desktop {

namespace {

constexpr const char* kRulesKey = "annotations/rules";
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

} // namespace

std::vector<mbd::RuleSet> KnownRules() {
    auto out = mbd::BuiltInRules();
    const auto own = static_cast<std::ptrdiff_t>(out.size());
    for (const auto& text : Settings().value(QLatin1String(kRulesKey)).toStringList()) {
        auto read = mbd::ParseRules(text.toStdString());
        if (read && !AreBuiltIn(read.value.name)) {
            out.push_back(std::move(read.value));
        }
    }
    std::sort(out.begin() + own, out.end(), [](const auto& a, const auto& b) { return QString::localeAwareCompare(QString::fromStdString(a.name), QString::fromStdString(b.name)) < 0; });
    return out;
}

bool AreBuiltIn(const std::string& name) {
    const auto& all = mbd::BuiltInRules();
    return std::any_of(all.begin(), all.end(), [&](const auto& each) { return each.name == name; });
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
