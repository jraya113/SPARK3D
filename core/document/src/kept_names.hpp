#pragma once

#include "body_record.hpp"

#include <set>
#include <string>
#include <vector>

namespace spark3d::document {

// How a feature keeps the names of the faces and edges that it makes. Private to core/document.
//
// New faces get numbers in the order in which the kernel lists them. That order can change with the size of the part, and
// a hole would then jump to another face. So a feature keeps what each of them comes from, see FeatureNode::madeNames.
// wall_names.hpp says what that is for a Shell, and face_origins.hpp for the others.

/// What UpdateTopologyIds puts before the number of a new face or edge
[[nodiscard]] std::string PrefixOf(const FeatureNode& f, const BodyRecord& body, bool isEdge);

[[nodiscard]] bool HasOwnNumber(const std::string& id, const std::string& prefix);

/// The names of the faces at each edge.
[[nodiscard]] std::vector<std::vector<std::string>> Beside(const BodyRecord& body);

struct NameRules {
    std::string prefix; // Of the names that count, see PrefixOf
    bool isEdge = false;
    double above = 0.0; // Two count as the same when they have more than this part of what they come from in common.
};

/// Gives the items with a number of their own the names that they had at the last rebuild, and keeps those that are new.
/// `from` says for each item what it comes from, sorted. It is empty for those that nothing is known of.
template <typename Ref>
void Keep(FeatureNode& f, std::vector<Ref>& refs, const std::vector<std::vector<std::string>>& from, const NameRules& rules,
          std::set<std::string>& usedIds);

/// Keeps the names as they are.
template <typename Ref>
void Read(FeatureNode& f, const std::vector<Ref>& refs, const std::vector<std::vector<std::string>>& from, const NameRules& rules);

} // namespace spark3d::document
