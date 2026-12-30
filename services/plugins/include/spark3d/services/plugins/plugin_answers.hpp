#pragma once

#include "spark3d/services/plugins/plugin.hpp"

#include <string>

namespace spark3d::services::plugins {

/// The questions of a command as a JSON list, for programs that answer them.
[[nodiscard]] std::string DescribeFields(const Command& command);

/// Checks answers from a program, a JSON object with the names of the fields. Adds the usual value of each field that
/// it leaves out. The result is what the script gets.
[[nodiscard]] kernel::Result<std::string> CompleteAnswers(const Command& command, const std::string& given);

} // namespace spark3d::services::plugins
