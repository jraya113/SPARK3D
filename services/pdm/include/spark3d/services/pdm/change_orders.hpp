#pragma once

#include "spark3d/services/pdm/vault_types.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace spark3d::services::pdm {

/// Where a change order is on its way. The values are saved.
enum class OrderState { Draft = 0, InReview = 1, Approved = 2, Released = 3, Obsolete = 4, Cancelled = 5 };
/// What a change order does with a file. The values are saved.
enum class OrderAction { Release = 0, MakeObsolete = 1 };

[[nodiscard]] std::string NameOf(OrderState state);

/// A change that is reviewed, approved and released as one.
struct ChangeOrder {
    Id id = 0; // Also its number for people
    std::string title;
    std::string reason;
    OrderState state = OrderState::Draft;
    std::string author;
    std::int64_t created = 0;
    std::int64_t changed = 0;
    int files = 0;
};

struct OrderFile {
    Id file = 0;
    std::string path;
    OrderAction action = OrderAction::Release;
    State state = State::InWork;
    int version = 0; // The one that is released, or was
    std::string revision;
    int before = 0; // The version that was released before. 0 without one
    std::string beforeRevision;
};

/// What a change order means for an assembly that uses one of its files.
enum class Effect {
    Included, // It is in the order too
    Follows,  // It takes the new version by itself
    Open,     // It holds the old version, and someone has to decide whether that is right
    Keeps,    // Someone decided that it keeps the old version
    Blocks    // It is in work and uses a file that becomes obsolete
};

struct OrderImpact {
    Id file = 0;
    std::string path;
    int version = 0;
    State state = State::InWork;
    std::string revision;
    std::string part;  // The file of the order that it uses. Of several, the closest one
    int distance = 0;  // 1 when it holds the file itself
    bool isTop = false; // Nothing else uses it
    Effect effect = Effect::Follows;
};

/// One line of the record about releases. No line ever changes, and each one holds the hash of the line before.
struct AuditRecord {
    Id id = 0;
    std::int64_t time = 0;
    std::string user;
    std::string action;
    std::string reason;
    std::string files; // One in each line, with the version and revision before and after
    std::string hash;
};

struct OrderDetails {
    ChangeOrder order;
    std::vector<OrderFile> files;
    std::vector<OrderImpact> impact;
    std::vector<AuditRecord> record; // Oldest first
    bool isIntact = true;            // False when someone changed the record of the vault outside SPARK3D
};

} // namespace spark3d::services::pdm
