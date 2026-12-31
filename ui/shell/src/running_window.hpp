#pragma once

namespace spark3d::ui::shell {

class SparkShellWindow;

/// Lets Spark Vault open files in this window instead of starting SPARK3D once more.
void TakeFilesFromVault(SparkShellWindow& window);

} // namespace spark3d::ui::shell
