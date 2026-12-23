#include "spark3d/document/clearance_settings.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <vector>

namespace spark3d::document {

using nlohmann::json;

ClearanceSettings ReadClearanceSettings(const ICommandSession& session) {
    const std::string text(session.Record(kClearanceRecord));
    if (text.empty()) {
        return {};
    }
    ClearanceSettings settings;
    try {
        const json j = json::parse(text);
        settings.least = std::clamp(j.value("least", 0.0), 0.0, 1.0e5);
        settings.withTouching = j.value("touching", false);
        settings.ignored = j.value("ignored", settings.ignored);
    } catch (const json::exception&) {
        return {};
    }
    std::set<std::string> bodies;
    for (const auto& body : session.ListBodies()) {
        bodies.insert(body.id);
    }
    std::erase_if(settings.ignored, [&](const auto& pair) { return !bodies.contains(pair.first) || !bodies.contains(pair.second); });
    return settings;
}

CommandResult StoreClearanceSettings(ICommandSession& session, const ClearanceSettings& settings) {
    if (settings == ClearanceSettings{}) {
        return session.SetRecord(kClearanceRecord, {});
    }
    const json j{{"least", settings.least}, {"touching", settings.withTouching}, {"ignored", settings.ignored}};
    return session.SetRecord(kClearanceRecord, j.dump(-1, ' ', false, json::error_handler_t::replace));
}

} // namespace spark3d::document
