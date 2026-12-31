#pragma once

#include "pdm_page.hpp"

#include <QString>

#include <functional>

namespace spark3d::ui::vault_app {

/// What the page of the vault gets from a program that has no documents of its own.
[[nodiscard]] desktop::PdmHost HostWithoutDocument(std::function<void(const QString& file)> open);

} // namespace spark3d::ui::vault_app
