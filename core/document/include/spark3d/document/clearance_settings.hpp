#pragma once

#include "spark3d/document/command_session.hpp"

#include <set>
#include <string>
#include <string_view>
#include <utility>

namespace spark3d::document {

/// The record that holds what the check of an assembly for gaps asks for.
inline constexpr std::string_view kClearanceRecord = "clearance";

struct ClearanceSettings {
    double least = 0.0; // mm
    bool withTouching = false;
    /// Pairs of bodies that are as they should be, such as a screw in its thread. The smaller ID comes first.
    std::set<std::pair<std::string, std::string>> ignored;

    friend bool operator==(const ClearanceSettings&, const ClearanceSettings&) = default;
};

/// Bodies that are gone no longer count.
[[nodiscard]] ClearanceSettings ReadClearanceSettings(const ICommandSession& session);
CommandResult StoreClearanceSettings(ICommandSession& session, const ClearanceSettings& settings);

} // namespace spark3d::document
