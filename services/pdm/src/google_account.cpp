#include "spark3d/services/pdm/google_account.hpp"

#ifdef SPARK3D_HAS_SECRET_STORE
#include "spark3d/services/cloud/storage_provider.hpp"
#endif

#include <QSettings>
#ifdef Q_OS_ANDROID
#include <QDir>
#include <QStandardPaths>
#endif

#include <map>

namespace spark3d::services::pdm {

namespace {

constexpr const char* kSecret = "client";
constexpr const char* kSignIn = "sign-in";
const QString kClientKey = QStringLiteral("client");

QSettings Settings() {
    return QSettings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("SPARK3D"), QStringLiteral("Google Drive"));
}

/// The secrets of this run.
std::map<std::string, std::string>& Known() {
    static std::map<std::string, std::string> known;
    return known;
}

/// Tests use a stand-in for Google, and must not touch what the user keeps.
bool UsesStore() {
    return !qEnvironmentVariableIsSet("SPARK3D_GOOGLE_STAND_IN");
}

// The three below work with the store of the system. False when there is none.
#if defined(Q_OS_ANDROID)

QSettings Private() {
    const QString folder = QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/../no_backup"));
    QDir().mkpath(folder);
    return QSettings(folder + QStringLiteral("/google.ini"), QSettings::IniFormat);
}

bool Keep(const char* name, const std::string& value) {
    auto settings = Private();
    settings.setValue(QString::fromLatin1(name), QString::fromStdString(value));
    settings.sync();
    return settings.status() == QSettings::NoError;
}

bool Find(const char* name, std::string& value) {
    value = Private().value(QString::fromLatin1(name)).toString().toStdString();
    return !value.empty();
}

void Drop(const char* name) {
    Private().remove(QString::fromLatin1(name));
}

#elif defined(SPARK3D_HAS_SECRET_STORE)

constexpr const char* kService = "SPARK3D Google Drive";

bool Keep(const char* name, const std::string& value) {
    return cloud::KeychainSecretStore().StoreSecret(kService, name, value).ok;
}

bool Find(const char* name, std::string& value) {
    return cloud::KeychainSecretStore().LoadSecret(kService, name, value).ok;
}

void Drop(const char* name) {
    static_cast<void>(cloud::KeychainSecretStore().DeleteSecret(kService, name));
}

#else

bool Keep(const char*, const std::string&) { return false; }
bool Find(const char*, std::string&) { return false; }
void Drop(const char*) {}

#endif

bool Store(const char* name, const std::string& value) {
    Known()[name] = value;
    return UsesStore() && Keep(name, value);
}

std::string Load(const char* name) {
    if (const auto found = Known().find(name); found != Known().end()) {
        return found->second;
    }
    std::string value;
    if (UsesStore() && Find(name, value)) {
        return Known()[name] = value;
    }
    return {};
}

} // namespace

std::optional<GoogleClient> GoogleAccount::Client() {
    const std::string id = Settings().value(kClientKey).toString().toStdString();
    if (id.empty()) { // Then the store of the system is not asked.
        return std::nullopt;
    }
    const GoogleClient client{id, Load(kSecret)};
    return client.secret.empty() ? std::nullopt : std::optional(client);
}

bool GoogleAccount::Remember(const GoogleClient& client) {
    const QString id = QString::fromStdString(client.id);
    if (Settings().value(kClientKey).toString() != id) {
        ForgetToken();
        Settings().setValue(kClientKey, id);
    }
    return Store(kSecret, client.secret);
}

std::string GoogleAccount::Token() {
    return Load(kSignIn);
}

bool GoogleAccount::RememberToken(const std::string& token) {
    return Store(kSignIn, token);
}

void GoogleAccount::ForgetToken() {
    Known()[kSignIn].clear(); // Also when the store below fails
    if (UsesStore()) {
        Drop(kSignIn);
    }
}

} // namespace spark3d::services::pdm
