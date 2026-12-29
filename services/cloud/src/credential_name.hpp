#pragma once

#include <QString>

#include <string>

namespace spark3d::services::cloud {

/// The name under which Windows keeps a secret. Both parts are UTF-8.
[[nodiscard]] inline std::wstring CredentialName(const std::string& service, const std::string& key) {
    return QString::fromStdString(service + "/" + key).toStdWString();
}

} // namespace spark3d::services::cloud
