#include "spark3d/electronics/board_update.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <set>

namespace spark3d::electronics {

namespace {

using nlohmann::json;
using ByReference = std::map<std::string, const Component*>;

constexpr double kSamePlace = 1e-3; // KiCad writes six decimals, and STEP files round

/// References that are there twice say nothing about which component is meant, so only the first counts.
ByReference Sorted(const Device& device) {
    ByReference out;
    for (const auto& component : device.components) {
        if (!component.reference.empty()) {
            out.emplace(component.reference, &component);
        }
    }
    return out;
}

bool SameSize(const Device& a, const Device& b) {
    return std::abs(a.size.u - b.size.u) < kSamePlace && std::abs(a.size.v - b.size.v) < kSamePlace;
}

double Median(std::vector<double> values) {
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::ranges::nth_element(values, middle);
    return *middle;
}

double Distance(const kernel::Vec3& a, const kernel::Vec3& b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}

/// Whether the pins lie differently around the component.
bool IsTurned(const Component& a, const Component& b) {
    if (a.pins.size() != b.pins.size()) {
        return false; // Another package, which is a change of its own.
    }
    for (std::size_t i = 0; i < a.pins.size(); ++i) {
        const auto& p = a.pins[i].position;
        const auto& q = b.pins[i].position;
        if (std::hypot((p.x - a.position.x) - (q.x - b.position.x), (p.y - a.position.y) - (q.y - b.position.y)) > kSamePlace) {
            return true;
        }
    }
    return false;
}

/// "1: GND, 2: OUT" for the pins whose connection is another one in `other`.
std::string Connections(const Component& component, const Component& other) {
    std::map<std::string, std::set<std::string>> there;
    for (const auto& pin : other.pins) {
        there[pin.number].insert(pin.net);
    }
    std::string out;
    std::set<std::string> named;
    for (const auto& pin : component.pins) {
        const auto same = there.find(pin.number);
        if ((same != there.end() && same->second.contains(pin.net)) || !named.insert(pin.number + '\n' + pin.net).second) {
            continue;
        }
        out += (out.empty() ? "" : ", ") + pin.number + ": " + (pin.net.empty() ? "-" : pin.net);
    }
    return out;
}

} // namespace

std::string Serialize(const BoardRecord& record) {
    const auto& source = record.source;
    json out{{"file", source.file}, {"middle", {source.middle.u, source.middle.v}}, {"features", source.features}};
    if (record.device) {
        out["device"] = Serialize(*record.device);
    }
    return out.dump(-1, ' ', false, json::error_handler_t::replace);
}

BoardRecord ParseBoardRecord(std::string_view text) try {
    const json j = json::parse(text);
    BoardRecord out;
    out.source.file = j.at("file").get<std::string>();
    out.source.middle = {j.at("middle").at(0).get<double>(), j.at("middle").at(1).get<double>()};
    out.source.features = j.at("features").get<std::map<std::string, std::string>>();
    if (!std::isfinite(out.source.middle.u) || !std::isfinite(out.source.middle.v)) {
        return {};
    }
    if (const auto device = j.find("device"); device != j.end()) {
        if (auto read = ParseDevice(device->get_ref<const std::string&>())) {
            out.device = std::move(read.value);
        }
    }
    return out;
} catch (const json::exception&) {
    return {};
}

kernel::Vec2 MiddleAfter(const Device& before, const kernel::Vec2& middleBefore, const Device& now) {
    if (SameSize(before, now)) {
        return middleBefore;
    }
    std::vector<double> u;
    std::vector<double> v;
    const auto old = Sorted(before);
    for (const auto& [reference, component] : Sorted(now)) {
        if (const auto same = old.find(reference); same != old.end()) {
            u.push_back(same->second->position.x - component->position.x);
            v.push_back(same->second->position.y - component->position.y);
        }
    }
    return u.empty() ? middleBefore : kernel::Vec2{Median(std::move(u)), Median(std::move(v))};
}

void Move(Device& device, const kernel::Vec2& by) {
    const auto move = [&by](kernel::Vec3& p) {
        p.x += by.u;
        p.y += by.v;
    };
    for (auto& component : device.components) {
        move(component.position);
        for (auto& pin : component.pins) {
            move(pin.position);
        }
    }
}

std::vector<BoardChange> CompareBoards(const Device& before, const Device& after) {
    using Kind = BoardChange::Kind;
    std::vector<BoardChange> out;
    if (!SameSize(before, after) || std::abs(before.thickness - after.thickness) > kSamePlace) {
        out.push_back({.kind = Kind::Size});
    }
    const auto old = Sorted(before);
    const auto now = Sorted(after);
    std::set<std::string> references;
    for (const auto* side : {&old, &now}) {
        for (const auto& entry : *side) {
            references.insert(entry.first);
        }
    }
    for (const auto& reference : references) {
        const auto was = old.find(reference);
        const auto is = now.find(reference);
        if (was == old.end()) {
            out.push_back({.kind = Kind::Added, .reference = reference, .after = is->second->value});
            continue;
        }
        if (is == now.end()) {
            out.push_back({.kind = Kind::Removed, .reference = reference, .before = was->second->value});
            continue;
        }
        const Component& a = *was->second;
        const Component& b = *is->second;
        if (a.value != b.value) {
            out.push_back({.kind = Kind::Value, .reference = reference, .before = a.value, .after = b.value});
        }
        if (a.package != b.package) {
            out.push_back({.kind = Kind::Package, .reference = reference, .before = a.package, .after = b.package});
        }
        const double distance = Distance(a.position, b.position);
        const bool flipped = a.onBottom != b.onBottom;
        const bool turned = flipped || (a.package == b.package && IsTurned(a, b));
        if (distance > kSamePlace || turned) {
            out.push_back({.kind = Kind::Moved, .reference = reference, .distance = distance > kSamePlace ? distance : 0.0, .turned = turned});
        }
        if (auto left = Connections(a, b), right = Connections(b, a); !left.empty() || !right.empty()) {
            out.push_back({.kind = Kind::Connections, .reference = reference, .before = std::move(left), .after = std::move(right)});
        }
    }
    return out;
}

} // namespace spark3d::electronics
