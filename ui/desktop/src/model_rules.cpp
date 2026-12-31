#include "model_rules.hpp"

#include "settings.hpp"

namespace spark3d::ui::desktop {

namespace {

const QString& Key() {
    static const QString kKey = QStringLiteral("checks/rules");
    return kKey;
}

} // namespace

std::vector<document::ModelCheck> KeptModelRules() {
    const auto kept = document::ParseChecks(Settings().value(Key()).toString().toStdString());
    return kept ? kept.value : document::UsualChecks();
}

void KeepModelRules(const std::vector<document::ModelCheck>& rules) {
    Settings().setValue(Key(), QString::fromStdString(document::SerializeChecks(rules)));
}

} // namespace spark3d::ui::desktop
