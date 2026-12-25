#include "spark3d/document/linked_file.hpp"

#include "spark3d/document/component.hpp"
#include "spark3d/package/file_names.hpp"
#include "spark3d/package/linked_file.hpp"

#include <utility>

namespace spark3d::document {

namespace {

ServerQuestion& Question() {
    static ServerQuestion question;
    return question;
}

} // namespace

void SetServerQuestion(ServerQuestion question) {
    Question() = std::move(question);
}

std::string LinkedFile(const std::filesystem::path& document, std::string_view file) {
    const auto whole = std::filesystem::absolute(document);
    const auto folder = whole.parent_path();
    const auto server = package::ServerOf(file);
    if (!server.empty() && server != package::ServerOf(ComponentFileName(whole)) &&
        (server == "?" || !Question() || !Question()(server))) {
        return ComponentFileName(package::PresentFile(folder / ComponentPath(file.substr(file.find_last_of("/\\") + 1))));
    }
    return ComponentFileName(package::PresentFile(folder / ComponentPath(file)));
}

} // namespace spark3d::document
