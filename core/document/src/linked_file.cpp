#include "spark3d/document/linked_file.hpp"

#include "spark3d/document/component.hpp"
#include "spark3d/package/documents.hpp"
#include "spark3d/package/file_names.hpp"
#include "spark3d/package/linked_file.hpp"

#include <utility>

namespace spark3d::document {

namespace {

ServerQuestion& Question() {
    static ServerQuestion question;
    return question;
}

FilesQuestion& AboutFiles() {
    static FilesQuestion question;
    return question;
}

} // namespace

void SetServerQuestion(ServerQuestion question) {
    Question() = std::move(question);
}

void SetFilesQuestion(FilesQuestion question) {
    AboutFiles() = std::move(question);
}

bool TakesPartsFromFiles(const std::filesystem::path& document) {
    return AboutFiles() && AboutFiles()(document);
}

std::string LinkedFile(const std::filesystem::path& document, std::string_view file) {
    const auto whole = std::filesystem::absolute(document);
    if (file.starts_with('#')) { // In the same file
        const package::Place place{package::FileOf(whole), std::string(file.substr(1))};
        const auto address = package::AddressOf(place);
        if (place.IsMain() || package::PlaceOf(address) == place) {
            return ComponentFileName(address);
        }
    }
    const auto folder = package::HomeOf(whole);
    const auto server = package::ServerOf(file);
    if (!server.empty() && server != package::ServerOf(ComponentFileName(whole)) &&
        (server == "?" || !Question() || !Question()(server))) {
        return ComponentFileName(package::PresentFile(folder / ComponentPath(file.substr(file.find_last_of("/\\") + 1))));
    }
    return ComponentFileName(package::PresentFile(folder / ComponentPath(file)));
}

} // namespace spark3d::document
