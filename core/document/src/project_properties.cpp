#include "spark3d/document/project_properties.hpp"

#include <nlohmann/json.hpp>

namespace spark3d::document {

using nlohmann::json;

ProjectProperties ParseProjectProperties(std::string_view text) {
    if (text.empty()) {
        return {};
    }
    try {
        const json j = json::parse(text);
        return {j.value("partNumber", std::string()), j.value("revision", std::string()), j.value("title", std::string()),
                j.value("description", std::string()), j.value("comments", std::string())};
    } catch (const json::exception&) {
        return {};
    }
}

CommandResult StoreProjectProperties(ICommandSession& session, const ProjectProperties& properties) {
    if (properties == ProjectProperties{}) {
        return session.SetRecord(kProjectRecord, {});
    }
    const json j{{"partNumber", properties.partNumber},
                 {"revision", properties.revision},
                 {"title", properties.title},
                 {"description", properties.description},
                 {"comments", properties.comments}};
    return session.SetRecord(kProjectRecord, j.dump(-1, ' ', false, json::error_handler_t::replace));
}

} // namespace spark3d::document
