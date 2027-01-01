#include "seat_places.hpp"

#include "spark3d/document/constraint_items.hpp"
#include "spark3d/document/fastener_stack.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

bool IsSamePlace(const kernel::Plane3& a, const kernel::Plane3& b) {
    const auto& [p, n, x] = a;
    const auto& [q, m, y] = b;
    return std::hypot(p.x - q.x, p.y - q.y, p.z - q.z) < 1.0e-3 && n.x * m.x + n.y * m.y + n.z * m.z > 0.999;
}

/// Tells a part from the same one that is turned over.
const char* SideOf(const kernel::Plane3& place) {
    const auto& n = place.normal;
    return n.x + 2.0 * n.y + 4.0 * n.z < 0.0 ? "-" : "+";
}

} // namespace

std::vector<SeatPlaces::Place> SeatPlaces::Of(const PickField& field, bool isTurned) {
    std::vector<Place> out;
    for (const auto& item : field.items) {
        const auto [at, isNew] = known_.try_emplace(item.bodyId + "/" + item.subId);
        if (const auto body = isNew ? session_.GetBodyShape(item.bodyId) : kernel::Result<kernel::Shape>{}; isNew && body) {
            at->second = item.kind == viewport::SelectionKind::Face ? document::SeatOnFace(body.value, item.occtIndex)
                                                                    : document::SeatOnEdge(body.value, item.occtIndex);
        }
        const auto& measured = at->second;
        if (!measured) {
            continue;
        }
        auto seat = *measured;
        if (isTurned) {
            seat.place.normal = Opposite(seat.place.normal);
        }
        // Two halves of one edge are one place.
        if (std::ranges::none_of(out, [&](const Place& other) { return IsSamePlace(other.seat.place, seat.place); })) {
            out.push_back({item.subId, seat});
        }
    }
    return out;
}

LibraryPicker::Place SeatPlaces::Decisive(const std::vector<Place>& places, bool isNew) {
    LibraryPicker::Place out;
    for (const auto& [item, seat] : places) {
        out.at += item + SideOf(seat.place);
        if (!out.seat || (seat.diameter > 0.0 && (out.seat->diameter <= 0.0 || seat.innerDiameter < out.seat->innerDiameter))) {
            out.seat = seat;
        }
    }
    out.hole = isNew && out.seat ? std::to_string(out.seat->diameter) + "/" + std::to_string(out.seat->innerDiameter) : out.at;
    return out;
}

const std::vector<double>& SeatPlaces::LengthsFor(const generators::LibraryItem& screw, const std::vector<Place>& places) {
    std::string key = screw.family + "/" + screw.size;
    std::vector<kernel::Plane3> planes;
    for (const auto& [item, seat] : places) {
        key += "/" + item + SideOf(seat.place);
        planes.push_back(seat.place);
    }
    if (std::exchange(measured_, key) != key) {
        lengths_.clear();
        for (const auto& length : document::LengthsForParts(session_, screw, planes)) {
            if (length) {
                lengths_.push_back(*length);
            }
        }
        std::ranges::sort(lengths_);
    }
    return lengths_;
}

std::optional<double> SeatPlaces::LongestFor(const generators::LibraryItem& screw, const std::vector<Place>& places) {
    const auto& lengths = LengthsFor(screw, places);
    return lengths.empty() ? std::nullopt : std::optional(lengths.back());
}

QString SeatPlaces::Advice(const std::string& file, const std::vector<Place>& places) {
    const auto screw = generators::ReadLibraryKey(file);
    const auto* family = screw ? generators::FindLibraryFamily(screw->family) : nullptr;
    if (!screw || !family || places.size() < 2) {
        return {};
    }
    const auto& lengths = LengthsFor(*screw, places);
    if (lengths.empty() || lengths.back() - lengths.front() < 1.0e-6) {
        return {};
    }
    return tr("These places need different lengths, from %1 to %2. All get the same one. For a better fit, place them in groups.")
        .arg(QString::fromStdString(generators::LibraryLengthText(*family, lengths.front())),
             QString::fromStdString(generators::LibraryLengthText(*family, lengths.back())));
}

} // namespace spark3d::ui::desktop
