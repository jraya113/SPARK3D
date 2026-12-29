#include "spark3d/document/point_clouds.hpp"

#include "file_bytes.hpp"
#include "spark3d/document/linked_file.hpp"
#include "spark3d/package/json_numbers.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <set>

namespace spark3d::document {

namespace {

using nlohmann::json;
using kernel::Vec3;

json ToJson(const Vec3& v) { return json::array({v.x, v.y, v.z}); }

Vec3 VecFrom(const json& j) {
    const auto v = j.get<std::array<double, 3>>();
    return std::all_of(v.begin(), v.end(), [](double each) { return std::isfinite(each); }) ? Vec3{v[0], v[1], v[2]} : Vec3{};
}

double Length(const Vec3& v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }

std::vector<PointCloudLink> Parse(std::string_view text) {
    std::vector<PointCloudLink> clouds;
    if (text.empty()) {
        return clouds;
    }
    try {
        std::set<int> ids;
        for (const auto& each : json::parse(text)) {
            PointCloudLink cloud;
            cloud.id = package::WholeNumber(each.at("id"));
            cloud.name = each.value("name", std::string());
            cloud.file = each.at("file").get<std::string>();
            cloud.unit = each.value("unit", cloud.unit);
            cloud.zero = VecFrom(each.at("zero"));
            cloud.place = {VecFrom(each.at("origin")), VecFrom(each.at("normal")), VecFrom(each.at("x"))};
            cloud.pointSize = std::clamp(each.value("size", cloud.pointSize), 1.0, 20.0);
            cloud.visible = each.value("visible", true);
            const auto& [origin, z, x] = cloud.place;
            const bool isPlace = std::abs(Length(z) - 1.0) < 1.0e-6 && std::abs(Length(x) - 1.0) < 1.0e-6 &&
                                 std::abs(z.x * x.x + z.y * x.y + z.z * x.z) < 1.0e-6;
            if (cloud.id > 0 && isPlace && std::isfinite(cloud.unit) && cloud.unit > 0.0 && !cloud.file.empty() && ids.insert(cloud.id).second) {
                clouds.push_back(std::move(cloud));
            }
        }
    } catch (const json::exception&) {
        return {};
    }
    return clouds;
}

std::string TextOf(const std::vector<PointCloudLink>& clouds) {
    if (clouds.empty()) {
        return {};
    }
    json all = json::array();
    for (const auto& cloud : clouds) {
        all.push_back({{"id", cloud.id}, {"name", cloud.name}, {"file", cloud.file}, {"unit", cloud.unit}, {"zero", ToJson(cloud.zero)},
                       {"origin", ToJson(cloud.place.origin)}, {"normal", ToJson(cloud.place.normal)}, {"x", ToJson(cloud.place.xDir)},
                       {"size", cloud.pointSize}, {"visible", cloud.visible}});
    }
    return all.dump(-1, ' ', false, json::error_handler_t::replace);
}

template <class Change>
void ChangeNames(std::map<std::string, std::string>& records, const Change& change) {
    const auto record = records.find(std::string(kPointCloudsRecord));
    if (record == records.end()) {
        return;
    }
    auto clouds = Parse(record->second);
    for (auto& cloud : clouds) {
        cloud.file = change(cloud.file);
    }
    record->second = TextOf(clouds);
    if (clouds.empty()) {
        records.erase(record);
    }
}

} // namespace

std::vector<PointCloudLink> ReadPointClouds(const ICommandSession& session) {
    return Parse(session.Record(kPointCloudsRecord));
}

CommandResult StorePointClouds(ICommandSession& session, const std::vector<PointCloudLink>& clouds) {
    return session.SetRecord(kPointCloudsRecord, TextOf(clouds));
}

void NamePointCloudsFrom(std::map<std::string, std::string>& records, const std::filesystem::path& document) {
    ChangeNames(records, [&](const std::string& file) { return NameFrom(document, file); });
}

void FindPointClouds(std::map<std::string, std::string>& records, const std::filesystem::path& document) {
    ChangeNames(records, [&](const std::string& file) { return LinkedFile(document, file); });
}

} // namespace spark3d::document
