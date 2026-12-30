#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::bim {

struct BimWorkset {
    std::string id;
    std::string name;
    bool visible = true;
    bool editable = true;
    std::string owner; // Empty when relinquished
};

/// Pure headless C++20 Revit-style Worksets & Design Options manager (zero Qt).
/// Supports multi-user workset check-out/relinquish ownership and named Design Option snapshots.
class BimWorksetManager {
public:
    BimWorksetManager();

    // --- Worksets ---
    void AddWorkset(const BimWorkset& ws);
    [[nodiscard]] const std::vector<BimWorkset>& Worksets() const noexcept { return worksets_; }
    bool SetWorksetVisible(std::string_view id, bool visible);
    [[nodiscard]] bool IsWorksetVisible(std::string_view id) const;
    bool CheckoutWorkset(std::string_view id, std::string_view user);
    bool RelinquishWorkset(std::string_view id, std::string_view user);
    void RelinquishAll(std::string_view user);

    // --- Design Options (Named Model Snapshots) ---
    void SaveDesignOption(const std::string& optionName, const IfcDocument& doc);
    [[nodiscard]] std::vector<std::string> DesignOptionNames() const;
    [[nodiscard]] std::optional<IfcDocument> LoadDesignOption(const std::string& optionName) const;
    bool RemoveDesignOption(const std::string& optionName);

    [[nodiscard]] const std::string& ActiveDesignOption() const noexcept { return activeOption_; }
    void SetActiveDesignOption(std::string name) { activeOption_ = std::move(name); }

private:
    std::vector<BimWorkset> worksets_;
    std::map<std::string, IfcDocument> designOptions_;
    std::string activeOption_ = "Main Model";
};

} // namespace spark3d::bim
