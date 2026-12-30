#pragma once

#include "body_record.hpp"
#include "feature_operations.hpp"

#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace spark3d::document {

/// What came out of one feature in the last rebuild.
struct RebuiltFeature {
    FeatureNode feature; // As the document has it afterwards, with its error
    std::vector<std::string> bodyIds;
    std::optional<std::vector<ToolStep>> tools; // Only of a feature that others repeat
    std::string constraintError;
};

/// Remembers the last rebuild of a part, so that the next one starts at the first feature that changed.
/// It compares everything a feature is made from, so undoing or a command that failed needs no special care.
/// Features only use earlier ones. One that is the same, after others that are the same, gives the same bodies.
class RebuildCheckpoints {
public:
    struct Start {
        std::size_t index = 0; // Of the first feature to evaluate
        std::shared_ptr<const std::vector<BodyRecord>> bodies; // As they are before it. Null at the beginning
    };

    /// Finds where a rebuild of `features` can start, and forgets what no longer holds. `repeated` has the
    /// features that others repeat.
    Start Begin(const std::vector<FeatureNode>& features, const std::set<std::string>& repeated,
                const std::map<std::string, std::string>& constraintErrors);

    /// Of the features before the start.
    [[nodiscard]] const RebuiltFeature& At(std::size_t index) const { return done_.at(index); }

    /// Call it before every feature that is evaluated, and once after the last one.
    void Before(std::size_t index, const std::vector<BodyRecord>& bodies);
    void Add(RebuiltFeature result);

    void Clear() { *this = {}; }

private:
    void Keep(std::size_t index, const std::vector<BodyRecord>& bodies);

    std::vector<RebuiltFeature> done_;
    std::map<std::size_t, std::shared_ptr<const std::vector<BodyRecord>>> bodies_; // By the number of features done
    std::size_t firstChanged_ = 0;
    std::size_t count_ = 0; // Of all features
    bool hasNews_ = false; // Since the last bodies that were kept
};

} // namespace spark3d::document
