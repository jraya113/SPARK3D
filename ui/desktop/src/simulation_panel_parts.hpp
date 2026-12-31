#pragma once

// What the panels of a study share.

#include "spark3d/kernel/kernel_adapter.hpp"

#include <QString>

#include <algorithm>
#include <array>
#include <string>
#include <vector>

namespace spark3d::ui::desktop::detail {

using kernel::Vec3;

inline constexpr std::array<Vec3, 6> kAxes{Vec3{1, 0, 0}, Vec3{-1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, -1, 0}, Vec3{0, 0, 1}, Vec3{0, 0, -1}};

[[nodiscard]] inline QString Text(const std::string& text) {
    return QString::fromStdString(text);
}

template <typename Item>
[[nodiscard]] Item* ById(std::vector<Item>& items, int id) {
    const auto it = std::find_if(items.begin(), items.end(), [id](const Item& item) { return item.id == id; });
    return it == items.end() ? nullptr : &*it;
}

template <typename Item>
void Put(std::vector<Item>& items, const Item& item) {
    if (auto* old = ById(items, item.id)) {
        *old = item;
    } else {
        items.push_back(item);
    }
}

} // namespace spark3d::ui::desktop::detail
