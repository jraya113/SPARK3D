#include "pdm_google.hpp"

#include "settings.hpp"

#ifdef SPARK3D_HAS_SECRET_STORE
#include "spark3d/services/cloud/storage_provider.hpp"
#endif

#include <map>

namespace spark3d::ui::desktop {

using namespace services::pdm;

namespace {

constexpr const char* kSecret = "client";
constexpr const char* kSignIn = "sign-in";
const QString kClientKey = QStringLiteral("pdm/googleClient");

/// The secrets of this run.
std::map<std::string, std::string>& Known() {
    static std::map<std::string, std::string> known;
    return known;
}

#ifdef SPARK3D_HAS_SECRET_STORE
constexpr const char* kService = "SPARK3D Google Drive";

/// Tests use a stand-in for Google, and must not touch what the user keeps.
bool UsesStore() {
    return !qEnvironmentVariableIsSet("SPARK3D_GOOGLE_STAND_IN");
}
#endif

bool Store(const char* name, const std::string& value) {
    Known()[name] = value;
#ifdef SPARK3D_HAS_SECRET_STORE
    if (UsesStore()) {
        return services::cloud::KeychainSecretStore().StoreSecret(kService, name, value).ok;
    }
#endif
    return false;
}

std::string Load(const char* name) {
    if (const auto found = Known().find(name); found != Known().end()) {
        return found->second;
    }
#ifdef SPARK3D_HAS_SECRET_STORE
    std::string value;
    if (UsesStore() && services::cloud::KeychainSecretStore().LoadSecret(kService, name, value).ok) {
        return Known()[name] = value;
    }
#endif
    return {};
}

} // namespace

std::optional<GoogleClient> PdmGoogle::Client() {
    const GoogleClient client{Settings().value(kClientKey).toString().toStdString(), Load(kSecret)};
    return client.id.empty() || client.secret.empty() ? std::nullopt : std::optional(client);
}

bool PdmGoogle::Remember(const GoogleClient& client) {
    const QString id = QString::fromStdString(client.id);
    if (Settings().value(kClientKey).toString() != id) {
        ForgetToken();
        Settings().setValue(kClientKey, id);
    }
    return Store(kSecret, client.secret);
}

std::string PdmGoogle::Token() {
    return Load(kSignIn);
}

bool PdmGoogle::RememberToken(const std::string& token) {
    return Store(kSignIn, token);
}

void PdmGoogle::ForgetToken() {
    Known()[kSignIn].clear(); // Also when the store below fails
#ifdef SPARK3D_HAS_SECRET_STORE
    if (UsesStore()) {
        static_cast<void>(services::cloud::KeychainSecretStore().DeleteSecret(kService, kSignIn));
    }
#endif
}

} // namespace spark3d::ui::desktop
