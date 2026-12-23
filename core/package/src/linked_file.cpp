#include "spark3d/package/linked_file.hpp"

#include <algorithm>

namespace spark3d::package {

std::string ServerOf(std::string_view file) {
    std::string name(file);
    std::transform(name.begin(), name.end(), name.begin(), [](char c) {
        return c == '\\' ? '/' : c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    });
    std::string_view rest(name);
    if (rest.starts_with("//?/") || rest.starts_with("//./") || rest.starts_with("/?" "?/")) {
        rest.remove_prefix(4);
        if (rest.size() > 1 && rest[0] >= 'a' && rest[0] <= 'z' && rest[1] == ':') {
            return {}; // A long name on a drive
        }
        if (!rest.starts_with("unc/")) {
            return "?";
        }
        rest.remove_prefix(4);
    } else if (rest.starts_with("//")) {
        rest.remove_prefix(2);
    } else {
        return {};
    }
    const auto server = rest.substr(0, rest.find('/'));
    return server.empty() || server == "?" || server == "." ? "?" : std::string(server);
}

} // namespace spark3d::package
