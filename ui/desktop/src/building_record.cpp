#include "building_record.hpp"

#include <algorithm>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

constexpr std::size_t kMostEntries = 10;
constexpr std::size_t kMostText = 100'000'000; // Bytes of all texts together. The buildings take a few times as much.

} // namespace

bool BuildingRecord::Read(std::string text) {
    if (text == text_) {
        return false;
    }
    text_ = std::move(text);
    error_.clear();
    building_.reset();
    if (text_.empty()) {
        return true;
    }
    const auto known = std::find_if(recent_.begin(), recent_.end(), [this](const auto& each) { return each.text == text_; });
    if (known != recent_.end()) {
        building_ = known->building;
        std::rotate(recent_.begin(), known, known + 1);
        return true;
    }
    auto read = bim::IfcDocument::ParseIfc4(text_);
    if (read) {
        building_ = read.value;
        Remember(text_, std::move(read.value));
    } else {
        error_ = read.error;
    }
    return true;
}

std::string BuildingRecord::Write(bim::IfcDocument building) {
    auto text = writer_.Write(building);
    Remember(text, std::move(building));
    return text;
}

void BuildingRecord::Remember(std::string text, bim::IfcDocument building) {
    recent_.push_front({std::move(text), std::move(building)});
    std::size_t size = 0;
    std::size_t keep = 0;
    for (const auto& each : recent_) {
        size += each.text.size();
        if (keep >= kMostEntries || (keep >= 2 && size > kMostText)) {
            break;
        }
        ++keep;
    }
    recent_.erase(recent_.begin() + static_cast<std::ptrdiff_t>(keep), recent_.end());
}

} // namespace spark3d::ui::desktop
