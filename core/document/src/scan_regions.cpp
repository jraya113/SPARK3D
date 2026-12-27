#include "spark3d/document/scan_regions.hpp"
#include "spark3d/package/json_numbers.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <limits>

namespace spark3d::document {

namespace {

using nlohmann::json;

constexpr int kMostKinds = 6;
constexpr std::size_t kMostTriangles = 50'000'000;

/// Neighbors in the file mostly belong to the same region, so it keeps how many follow each other.
json RunsOf(const std::vector<int>& of) {
    json runs = json::array();
    for (std::size_t i = 0; i < of.size();) {
        std::size_t next = i + 1;
        while (next < of.size() && of[next] == of[i]) {
            ++next;
        }
        runs.push_back(of[i]);
        runs.push_back(next - i);
        i = next;
    }
    return runs;
}

std::vector<int> FromRuns(const json& runs, std::size_t regions) {
    std::vector<int> of;
    for (std::size_t i = 0; i + 1 < runs.size(); i += 2) {
        const auto region = package::WholeNumber<std::size_t>(runs[i]);
        const auto count = package::WholeNumber<std::size_t>(runs[i + 1]);
        if (region >= regions || count > kMostTriangles - of.size()) {
            return {};
        }
        of.insert(of.end(), count, static_cast<int>(region));
    }
    return of;
}

} // namespace

std::uint64_t MarkOf(const kernel::Triangles& mesh) {
    std::uint64_t mark = 14695981039346656037ULL; // FNV-1a
    for (const auto& corners : mesh.corners) {
        for (const auto corner : corners) {
            mark = (mark ^ corner) * 1099511628211ULL;
        }
    }
    return mark;
}

std::vector<ScanRegions> ReadScanRegions(const ICommandSession& session) {
    std::vector<ScanRegions> all;
    const auto text = session.Record(kScanRegionsRecord);
    if (text.empty()) {
        return all;
    }
    try {
        for (const auto& each : json::parse(text)) {
            ScanRegions one;
            one.bodyId = each.at("body").get<std::string>();
            one.mark = each.at("mark").get<std::uint64_t>();
            one.kinds = package::WholeNumbers(each.at("kinds"));
            for (auto& kind : one.kinds) {
                kind = kind >= 0 && kind < kMostKinds ? kind : 0;
            }
            one.of = FromRuns(each.at("runs"), one.kinds.size());
            if (!one.bodyId.empty() && !one.of.empty()) {
                all.push_back(std::move(one));
            }
        }
    } catch (const json::exception&) {
        return {};
    }
    return all;
}

ScanRegions RegionsOf(const ICommandSession& session, const std::string& bodyId, const kernel::Triangles& mesh) {
    for (auto& each : ReadScanRegions(session)) {
        if (each.bodyId == bodyId && each.of.size() == mesh.corners.size() && each.mark == MarkOf(mesh)) {
            return std::move(each);
        }
    }
    ScanRegions none;
    none.bodyId = bodyId;
    none.mark = MarkOf(mesh);
    return none;
}

CommandResult StoreScanRegions(ICommandSession& session, const ScanRegions& regions) {
    const auto bodies = session.ListBodies();
    json all = json::array();
    const auto add = [&all](const ScanRegions& each) {
        all.push_back({{"body", each.bodyId}, {"mark", each.mark}, {"kinds", each.kinds}, {"runs", RunsOf(each.of)}});
    };
    for (const auto& each : ReadScanRegions(session)) {
        if (each.bodyId != regions.bodyId &&
            std::any_of(bodies.begin(), bodies.end(), [&each](const auto& body) { return body.id == each.bodyId; })) {
            add(each);
        }
    }
    if (!regions.of.empty()) {
        add(regions);
    }
    return session.SetRecord(kScanRegionsRecord, all.empty() ? std::string() : all.dump());
}

} // namespace spark3d::document
