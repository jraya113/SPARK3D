#pragma once

#include "spark3d/services/pdm/google_drive.hpp"

#include <optional>
#include <string>

namespace spark3d::services::pdm {

/// What this device remembers about Google. The secrets are with the operating system, in its store for passwords, and
/// never in the settings of SPARK3D. Android has no such store that needs no library, so they are in a folder that only
/// this app can read and that is left out of backups. Without either they last until the program ends.
class GoogleAccount {
public:
    /// The client file that the user chose before.
    [[nodiscard]] static std::optional<GoogleClient> Client();
    /// Another client also needs another sign-in. False when it is only known until the program ends.
    static bool Remember(const GoogleClient& client);
    /// The lasting sign-in. Empty when the user has to sign in.
    [[nodiscard]] static std::string Token();
    static bool RememberToken(const std::string& token);
    static void ForgetToken();
};

} // namespace spark3d::services::pdm
