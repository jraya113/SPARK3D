#pragma once

#include <QString>

namespace spark3d::ui::help {

/// The programs that have a manual and an About window. They share this library.
enum class Program { Spark3d,
                     SparkVault };

/// Says which one is running. SPARK3D, until something else is set.
void SetProgram(Program program);
[[nodiscard]] Program CurrentProgram();
[[nodiscard]] QString ProgramName();

} // namespace spark3d::ui::help
