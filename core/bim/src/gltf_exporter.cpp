#include "spark3d/bim/gltf_exporter.hpp"

#include "spark3d/bim/plain_text.hpp"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <vector>

namespace spark3d::bim {

namespace {

using json = nlohmann::json;

std::string Base64Encode(const std::vector<std::uint8_t>& data) {
    static constexpr char kTable[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((data.size() + 2) / 3) * 4);
    std::size_t i = 0;
    while (i + 2 < data.size()) {
        const std::uint32_t v = (static_cast<std::uint32_t>(data[i]) << 16) |
                                (static_cast<std::uint32_t>(data[i + 1]) << 8) |
                                static_cast<std::uint32_t>(data[i + 2]);
        out.push_back(kTable[(v >> 18) & 63]);
        out.push_back(kTable[(v >> 12) & 63]);
        out.push_back(kTable[(v >> 6) & 63]);
        out.push_back(kTable[v & 63]);
        i += 3;
    }
    if (i < data.size()) {
        const std::uint32_t a = data[i];
        const std::uint32_t b = (i + 1 < data.size()) ? data[i + 1] : 0u;
        const std::uint32_t v = (a << 16) | (b << 8);
        out.push_back(kTable[(v >> 18) & 63]);
        out.push_back(kTable[(v >> 12) & 63]);
        out.push_back((i + 1 < data.size()) ? kTable[(v >> 6) & 63] : '=');
        out.push_back('=');
    }
    return out;
}

template <typename T>
void AppendBytes(std::vector<std::uint8_t>& buf, const T& val) {
    const auto* ptr = reinterpret_cast<const std::uint8_t*>(&val);
    buf.insert(buf.end(), ptr, ptr + sizeof(T));
}

} // namespace

Result<std::string> GltfExporter::ExportSceneGltfJson(const RenderScene& scene) {
    std::vector<std::uint8_t> bin;
    json bufferViews = json::array();
    json accessors = json::array();
    json materials = json::array();
    json meshes = json::array();
    json nodes = json::array();
    json sceneNodes = json::array();

    for (std::size_t ni = 0; ni < scene.nodes.size(); ++ni) {
        const auto& node = scene.nodes[ni];
        if (node.vertices.empty() || node.indices.empty()) continue;

        // Positions (float3)
        while (bin.size() % 4 != 0) bin.push_back(0);
        const std::size_t posOffset = bin.size();
        float minP[3] = {std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
        float maxP[3] = {std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest()};
        for (const auto& v : node.vertices) {
            const float x = static_cast<float>(v.position.x);
            const float y = static_cast<float>(v.position.z); // Y-up glTF convention
            const float z = static_cast<float>(-v.position.y);
            minP[0] = std::min(minP[0], x); maxP[0] = std::max(maxP[0], x);
            minP[1] = std::min(minP[1], y); maxP[1] = std::max(maxP[1], y);
            minP[2] = std::min(minP[2], z); maxP[2] = std::max(maxP[2], z);
            AppendBytes(bin, x);
            AppendBytes(bin, y);
            AppendBytes(bin, z);
        }
        const std::size_t posLen = bin.size() - posOffset;
        const auto posBv = bufferViews.size();
        bufferViews.push_back({{"buffer", 0}, {"byteOffset", posOffset}, {"byteLength", posLen}, {"target", 34962}});
        const auto posAcc = accessors.size();
        accessors.push_back({
            {"bufferView", posBv}, {"componentType", 5126}, {"count", node.vertices.size()},
            {"type", "VEC3"}, {"min", {minP[0], minP[1], minP[2]}}, {"max", {maxP[0], maxP[1], maxP[2]}}
        });

        // Indices (uint32)
        const std::size_t idxOffset = bin.size();
        for (std::uint32_t idx : node.indices) {
            AppendBytes(bin, idx);
        }
        const std::size_t idxLen = bin.size() - idxOffset;
        const auto idxBv = bufferViews.size();
        bufferViews.push_back({{"buffer", 0}, {"byteOffset", idxOffset}, {"byteLength", idxLen}, {"target", 34963}});
        const auto idxAcc = accessors.size();
        accessors.push_back({
            {"bufferView", idxBv}, {"componentType", 5125}, {"count", node.indices.size()}, {"type", "SCALAR"}
        });

        const auto matIdx = materials.size();
        materials.push_back({
            {"name", node.globalId + "_mat"},
            {"pbrMetallicRoughness", {
                {"baseColorFactor", {node.color.r, node.color.g, node.color.b, node.color.a}},
                {"metallicFactor", 0.1},
                {"roughnessFactor", 0.65}
            }},
            {"alphaMode", node.color.a < 0.99f ? "BLEND" : "OPAQUE"}
        });

        const auto meshIdx = meshes.size();
        meshes.push_back({
            {"name", node.globalId},
            {"primitives", json::array({{
                {"attributes", {{"POSITION", posAcc}}},
                {"indices", idxAcc},
                {"material", matIdx}
            }})}
        });

        const auto nodeIdx = nodes.size();
        nodes.push_back({{"name", node.name}, {"mesh", meshIdx}});
        sceneNodes.push_back(nodeIdx);
    }

    const std::string dataUri = "data:application/octet-stream;base64," + Base64Encode(bin);
    json root = {
        {"asset", {{"version", "2.0"}, {"generator", "SPARK3D-BIM"}}},
        {"scene", 0},
        {"scenes", json::array({{{"nodes", sceneNodes}}})},
        {"nodes", nodes},
        {"meshes", meshes},
        {"materials", materials},
        {"accessors", accessors},
        {"bufferViews", bufferViews},
        {"buffers", json::array({{{"byteLength", bin.size()}, {"uri", dataUri}}})}
    };
    return Result<std::string>::Success(root.dump(2));
}

Result<bool> GltfExporter::WriteGltfFile(
    const std::string& gltfJson,
    const std::filesystem::path& outputPath) {
    if (outputPath.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(outputPath.parent_path(), ec);
    }
    std::ofstream f(outputPath, std::ios::binary | std::ios::trunc);
    if (!f.is_open()) {
        return Result<bool>::Failure("Failed to open glTF output path: " + PathText(outputPath));
    }
    f << gltfJson;
    return f.good()
        ? Result<bool>::Success(true)
        : Result<bool>::Failure("Failed to write glTF output path: " + PathText(outputPath));
}

} // namespace spark3d::bim
