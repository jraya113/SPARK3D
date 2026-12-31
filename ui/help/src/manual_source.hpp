#pragma once

#include "spark3d/ui/help/program.hpp"

#include <QString>

namespace spark3d::ui::help {

/// The Markdown of a program's manual. That of Spark Vault takes the chapters about the vault from the one of SPARK3D, so
/// that nothing is written twice. README.md describes the signs for it.
[[nodiscard]] QString ManualSource(Program program);

} // namespace spark3d::ui::help
