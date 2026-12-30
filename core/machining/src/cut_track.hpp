#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace spark3d::machining {

/// Points with a number and a height that are looked up by their place
class PointField {
public:
    struct Entry {
        kernel::Vec2 at{};
        double z = 0.0;
        int number = 0;
    };

    explicit PointField(double reach) : tile_(reach) {}

    void Add(const Entry& entry) { tiles_[KeyOf(Tile(entry.at.u), Tile(entry.at.v))].push_back(entry); }

    /// Calls `visit` with each point that is at most the reach away
    template <class Visit>
    void Near(const kernel::Vec2& p, const Visit& visit) const {
        const std::int64_t column = Tile(p.u);
        const std::int64_t row = Tile(p.v);
        for (std::int64_t r = row - 1; r <= row + 1; ++r) {
            for (std::int64_t c = column - 1; c <= column + 1; ++c) {
                const auto found = tiles_.find(KeyOf(c, r));
                if (found == tiles_.end()) {
                    continue;
                }
                for (const auto& entry : found->second) {
                    visit(entry);
                }
            }
        }
    }

private:
    [[nodiscard]] std::int64_t Tile(double value) const;
    [[nodiscard]] static std::int64_t KeyOf(std::int64_t column, std::int64_t row) { return row * 4'000'037 + column; }

    double tile_;
    std::unordered_map<std::int64_t, std::vector<Entry>> tiles_;
};

} // namespace spark3d::machining
