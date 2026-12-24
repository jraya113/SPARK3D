#pragma once

#include "spark3d/services/pdm/google_drive.hpp"

#include <QString>

#include <optional>
#include <string>

namespace spark3d::ui::desktop {

/// What this computer remembers about Google. The secrets are with the operating system, in its store for passwords, and
/// never in the settings of SPARK3D. Without such a store they last until the program ends.
class PdmGoogle {
public:
    /// The client file that the user chose before.
    [[nodiscard]] static std::optional<services::pdm::GoogleClient> Client();
    /// Another client also needs another sign-in. False when it is only known until the program ends.
    static bool Remember(const services::pdm::GoogleClient& client);
    /// The lasting sign-in. Empty when the user has to sign in.
    [[nodiscard]] static std::string Token();
    static bool RememberToken(const std::string& token);
    static void ForgetToken();
};

} // namespace spark3d::ui::desktop
