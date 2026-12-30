#include "spark3d/bim/worksets.hpp"

#include <algorithm>

namespace spark3d::bim {

BimWorksetManager::BimWorksetManager() {
    worksets_ = {
        {"WS_SHARED", "Shared Levels and Grids", true, true, ""},
        {"WS_ARCH",   "Workset1 - Architecture", true, true, ""},
        {"WS_STRUCT", "Structure",               true, true, ""},
        {"WS_MEP",    "MEP",                     true, true, ""},
    };
}

void BimWorksetManager::AddWorkset(const BimWorkset& ws) {
    for (auto& existing : worksets_) {
        if (existing.id == ws.id) {
            existing = ws;
            return;
        }
    }
    worksets_.push_back(ws);
}

bool BimWorksetManager::SetWorksetVisible(std::string_view id, bool visible) {
    for (auto& ws : worksets_) {
        if (ws.id == id) {
            ws.visible = visible;
            return true;
        }
    }
    return false;
}

bool BimWorksetManager::IsWorksetVisible(std::string_view id) const {
    for (const auto& ws : worksets_) {
        if (ws.id == id) return ws.visible;
    }
    return true;
}

bool BimWorksetManager::CheckoutWorkset(std::string_view id, std::string_view user) {
    for (auto& ws : worksets_) {
        if (ws.id == id) {
            if (!ws.owner.empty() && ws.owner != user) return false; // Owned by another user
            ws.owner = std::string(user);
            ws.editable = true;
            return true;
        }
    }
    return false;
}

bool BimWorksetManager::RelinquishWorkset(std::string_view id, std::string_view user) {
    for (auto& ws : worksets_) {
        if (ws.id == id && (ws.owner == user || ws.owner.empty())) {
            ws.owner.clear();
            return true;
        }
    }
    return false;
}

void BimWorksetManager::RelinquishAll(std::string_view user) {
    for (auto& ws : worksets_) {
        if (ws.owner == user) ws.owner.clear();
    }
}

void BimWorksetManager::SaveDesignOption(const std::string& optionName, const IfcDocument& doc) {
    designOptions_[optionName] = doc;
    activeOption_ = optionName;
}

std::vector<std::string> BimWorksetManager::DesignOptionNames() const {
    std::vector<std::string> names;
    names.reserve(designOptions_.size());
    for (const auto& [k, v] : designOptions_) {
        (void)v;
        names.push_back(k);
    }
    return names;
}

std::optional<IfcDocument> BimWorksetManager::LoadDesignOption(const std::string& optionName) const {
    auto it = designOptions_.find(optionName);
    if (it == designOptions_.end()) return std::nullopt;
    return it->second;
}

bool BimWorksetManager::RemoveDesignOption(const std::string& optionName) {
    return designOptions_.erase(optionName) > 0;
}

} // namespace spark3d::bim
