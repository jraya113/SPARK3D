#include "spark3d/bim/export_formats.hpp"

#include "spark3d/bim/plain_text.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <numbers>
#include <sstream>

namespace spark3d::bim {

namespace {

using json = nlohmann::json;

void AppendLeFloat(std::vector<std::uint8_t>& buf, float v) {
    const auto* p = reinterpret_cast<const std::uint8_t*>(&v);
    buf.insert(buf.end(), p, p + 4);
}

void AppendLeU32(std::vector<std::uint8_t>& buf, std::uint32_t v) {
    buf.push_back(static_cast<std::uint8_t>(v & 0xFFu));
    buf.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
    buf.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFFu));
    buf.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFFu));
}

} // namespace

std::string BimExportFormats::ExportCobieSpacesCsv(const IfcDocument& doc) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(2);
    out << "Name,CreatedBy,FloorName,Description,GrossAreaM2,UsableHeightM,Occupancy\n";
    for (const auto& el : doc.Elements()) {
        if (el.type != IfcElementType::Space) continue;
        const auto lvl = doc.FindLevel(el.levelGlobalId);
        const auto occIt = el.properties.find("Occupancy");
        out << el.globalId << ",Spark Designer,"
            << (lvl ? lvl->name : "Unassigned") << ","
            << el.name << ","
            << (el.bounds.SizeX() * el.bounds.SizeY()) << ","
            << el.bounds.SizeZ() << ","
            << (occIt != el.properties.end() ? occIt->second : "0") << "\n";
    }
    return out.str();
}

std::string BimExportFormats::ExportCobieComponentsCsv(const IfcDocument& doc) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(2);
    out << "Name,TypeName,Space,Description,ExtEntity,Material,Phase\n";
    for (const auto& el : doc.Elements()) {
        if (el.type == IfcElementType::Space) continue;
        out << el.globalId << ","
            << (el.familyTypeId.empty() ? "Generic" : el.familyTypeId) << ","
            << el.levelGlobalId << ","
            << el.name << ","
            << ToIfcEntityName(el.type) << ","
            << el.materialName << ","
            << ToPhaseLabel(el.phase) << "\n";
    }
    return out.str();
}

std::string BimExportFormats::ExportFootprintGeoJson(
    const IfcDocument& doc,
    double originLon,
    double originLat) {
    constexpr double kMetersPerDegLat = 111320.0;
    const double metersPerDegLon = std::max(1.0, kMetersPerDegLat * std::cos(originLat * std::numbers::pi / 180.0));

    json features = json::array();
    for (const auto& el : doc.Elements()) {
        if (el.type != IfcElementType::Slab && el.type != IfcElementType::Wall) continue;
        const auto toLon = [&](double x) { return originLon + x / metersPerDegLon; };
        const auto toLat = [&](double y) { return originLat + y / kMetersPerDegLat; };
        const double x0 = el.bounds.min.x, y0 = el.bounds.min.y;
        const double x1 = el.bounds.max.x, y1 = el.bounds.max.y;
        features.push_back({
            {"type", "Feature"},
            {"properties", {
                {"globalId", el.globalId},
                {"name", el.name},
                {"entity", ToIfcEntityName(el.type)},
                {"level", el.levelGlobalId},
                {"heightM", el.bounds.SizeZ()},
            }},
            {"geometry", {
                {"type", "Polygon"},
                {"coordinates", json::array({json::array({
                    {toLon(x0), toLat(y0)},
                    {toLon(x1), toLat(y0)},
                    {toLon(x1), toLat(y1)},
                    {toLon(x0), toLat(y1)},
                    {toLon(x0), toLat(y0)},
                })})},
            }},
        });
    }
    json root = {{"type", "FeatureCollection"}, {"features", features}};
    return root.dump(2);
}

std::vector<std::uint8_t> BimExportFormats::ExportSceneBinaryStl(const RenderScene& scene) {
    std::vector<std::uint8_t> buf;
    std::uint32_t triCount = 0;
    for (const auto& n : scene.nodes) {
        triCount += static_cast<std::uint32_t>(n.indices.size() / 3);
    }
    buf.reserve(84u + static_cast<std::size_t>(triCount) * 50u);
    const char header[80] = "Spark Designer Binary STL Massing Export";
    buf.insert(buf.end(), reinterpret_cast<const std::uint8_t*>(header),
               reinterpret_cast<const std::uint8_t*>(header) + 80);
    AppendLeU32(buf, triCount);

    for (const auto& node : scene.nodes) {
        for (std::size_t i = 0; i + 2 < node.indices.size(); i += 3) {
            const auto& v0 = node.vertices[node.indices[i]];
            const auto& v1 = node.vertices[node.indices[i + 1]];
            const auto& v2 = node.vertices[node.indices[i + 2]];
            AppendLeFloat(buf, static_cast<float>(v0.normal.x));
            AppendLeFloat(buf, static_cast<float>(v0.normal.y));
            AppendLeFloat(buf, static_cast<float>(v0.normal.z));
            for (const auto* v : {&v0, &v1, &v2}) {
                AppendLeFloat(buf, static_cast<float>(v->position.x));
                AppendLeFloat(buf, static_cast<float>(v->position.y));
                AppendLeFloat(buf, static_cast<float>(v->position.z));
            }
            buf.push_back(0);
            buf.push_back(0);
        }
    }
    return buf;
}

Result<bool> BimExportFormats::WriteBinaryFile(
    const std::vector<std::uint8_t>& bytes,
    const std::filesystem::path& outputPath) {
    if (outputPath.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(outputPath.parent_path(), ec);
    }
    std::ofstream f(outputPath, std::ios::binary | std::ios::trunc);
    if (!f.is_open()) {
        return Result<bool>::Failure("Failed to open binary output file: " + PathText(outputPath));
    }
    f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return f.good()
        ? Result<bool>::Success(true)
        : Result<bool>::Failure("Failed to write binary output file: " + PathText(outputPath));
}

} // namespace spark3d::bim
