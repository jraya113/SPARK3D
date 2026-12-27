#include "mesh_parts.hpp"
#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/package/json_numbers.hpp"
#include "spark3d/package/package.hpp"
#include "spark3d/process/process_runner.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace spark3d::io {

namespace {

using nlohmann::json;
using Bytes = std::vector<std::uint8_t>;

constexpr std::uint32_t kGlbMagic = 0x46546C67U;
constexpr std::uint32_t kJsonChunk = 0x4E4F534AU;
constexpr std::uint32_t kBinaryChunk = 0x004E4942U;
constexpr int kFloat = 5126;

/// glTF uses meters with Y up, and SPARK3D uses millimeters with Z up.
constexpr Placement kFromGltf{{1000.0, 0.0, 0.0}, {0.0, 0.0, 1000.0}, {0.0, -1000.0, 0.0}, {}};

std::uint32_t ReadLe32(const Bytes& bytes, std::size_t offset) {
    std::uint32_t v = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        v |= std::uint32_t{bytes[offset + i]} << (8U * i);
    }
    return v;
}

/// Reads a non-negative integer member. Throws when it is present with another type.
std::size_t Unsigned(const json& obj, const char* key, std::optional<std::size_t> fallback = {}) {
    const auto it = obj.find(key);
    if (it == obj.end()) {
        if (fallback) {
            return *fallback;
        }
        throw std::runtime_error(std::string("missing \"") + key + '"');
    }
    if (!it->is_number_unsigned()) {
        throw std::runtime_error(std::string("\"") + key + "\" is not a non-negative integer");
    }
    return it->get<std::size_t>();
}

Bytes ReadWholeFile(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file || !std::filesystem::is_regular_file(path)) {
        throw std::runtime_error("unable to open " + process::PathToUtf8(path.filename()));
    }
    Bytes bytes(static_cast<std::size_t>(file.tellg()));
    file.seekg(0, std::ios::beg);
    if (!bytes.empty() && !file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
        throw std::runtime_error("unable to read " + process::PathToUtf8(path.filename()));
    }
    return bytes;
}

Bytes DecodeBase64(std::string_view text) {
    Bytes out;
    out.reserve(text.size() / 4 * 3);
    std::uint32_t bits = 0;
    int have = 0;
    for (const char c : text) {
        int v = 0;
        if (c >= 'A' && c <= 'Z') {
            v = c - 'A';
        } else if (c >= 'a' && c <= 'z') {
            v = c - 'a' + 26;
        } else if (c >= '0' && c <= '9') {
            v = c - '0' + 52;
        } else if (c == '+') {
            v = 62;
        } else if (c == '/') {
            v = 63;
        } else if (c == '=') {
            break;
        } else {
            throw std::runtime_error("the embedded data is damaged");
        }
        bits = (bits << 6U) | static_cast<std::uint32_t>(v);
        have += 6;
        if (have >= 8) {
            have -= 8;
            out.push_back(static_cast<std::uint8_t>((bits >> have) & 0xFFU));
        }
    }
    return out;
}

/// Turns "%20" and the like back into characters.
std::u8string DecodePercent(std::string_view text) {
    const auto digit = [](char c) {
        return c >= '0' && c <= '9'   ? c - '0'
               : c >= 'a' && c <= 'f' ? c - 'a' + 10
               : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                      : -1;
    };
    std::u8string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '%' && i + 2 < text.size() && digit(text[i + 1]) >= 0 && digit(text[i + 2]) >= 0) {
            out.push_back(static_cast<char8_t>(digit(text[i + 1]) * 16 + digit(text[i + 2])));
            i += 2;
        } else {
            out.push_back(static_cast<char8_t>(text[i]));
        }
    }
    return out;
}

/// The numbers of one accessor. Its whole extent was checked to lie inside the data.
struct Numbers {
    const std::uint8_t* data = nullptr;
    std::size_t stride = 0;
    std::size_t count = 0;
};

class GltfReader {
public:
    GltfReader(const json& gltf, std::optional<Bytes> embedded, std::filesystem::path folder)
        : gltf_(gltf), folder_(std::move(folder)) {
        const auto buffers = gltf.value("buffers", json::array());
        for (std::size_t i = 0; i < std::max<std::size_t>(buffers.size(), embedded ? 1 : 0); ++i) {
            const bool hasUri = i < buffers.size() && buffers[i].contains("uri");
            if (i == 0 && embedded && !hasUri) {
                buffers_.push_back(std::move(*embedded));
            } else if (hasUri) {
                buffers_.push_back(Load(buffers[i].at("uri").get<std::string>()));
            } else {
                throw std::runtime_error("the file has no data for buffer " + std::to_string(i));
            }
        }
    }

    std::vector<MeshPart> Read() {
        for (const auto& name : gltf_.value("extensionsRequired", json::array())) {
            const auto text = name.get<std::string>();
            if (text.find("compression") != std::string::npos || text.find("quantization") != std::string::npos) {
                throw std::runtime_error("its geometry is compressed with " + text +
                                         ". Save it without compression in the program it comes from");
            }
        }
        if (!gltf_.contains("nodes")) {
            const std::size_t count = gltf_.at("meshes").size();
            for (std::size_t i = 0; i < count; ++i) {
                AddMesh(i, kFromGltf, {});
            }
            return std::move(parts_);
        }
        const auto& nodes = gltf_.at("nodes");
        visited_.assign(nodes.size(), 0);
        if (gltf_.contains("scenes") && !gltf_.at("scenes").empty()) {
            for (const auto& root : gltf_.at("scenes").at(Unsigned(gltf_, "scene", 0)).value("nodes", json::array())) {
                AddNode(IndexOf(root), kFromGltf);
            }
        } else {
            std::vector<char> isChild(nodes.size(), 0);
            for (const auto& node : nodes) {
                for (const auto& child : node.value("children", json::array())) {
                    isChild.at(IndexOf(child)) = 1;
                }
            }
            for (std::size_t i = 0; i < nodes.size(); ++i) {
                if (isChild[i] == 0) {
                    AddNode(i, kFromGltf);
                }
            }
        }
        return std::move(parts_);
    }

private:
    static std::size_t IndexOf(const json& value) {
        if (!value.is_number_unsigned()) {
            throw std::runtime_error("an index is not a non-negative integer");
        }
        return package::WholeNumber<std::size_t>(value);
    }

    /// Only takes data from inside the file and from files beside it. Anything else could make a
    /// downloaded model read private files or call a server.
    Bytes Load(const std::string& uri) const {
        if (uri.starts_with("data:")) {
            const auto start = uri.find(";base64,");
            if (start == std::string::npos) {
                throw std::runtime_error("the embedded data has an unknown form");
            }
            return DecodeBase64(std::string_view(uri).substr(start + 8));
        }
        const std::filesystem::path name(DecodePercent(uri));
        const bool leaves = std::any_of(name.begin(), name.end(), [](const auto& step) { return step == ".."; });
        if (name.empty() || name.is_absolute() || name.has_root_path() || leaves || uri.find(':') != std::string::npos) {
            throw std::runtime_error("its data is not in the folder of the file");
        }
        return ReadWholeFile(folder_ / name);
    }

    static std::array<double, 16> NumbersOf(const json& values, std::size_t count) {
        std::array<double, 16> out{};
        if (!values.is_array() || values.size() != count) {
            throw std::runtime_error("a node has an invalid position");
        }
        for (std::size_t i = 0; i < count; ++i) {
            out[i] = values[i].get<double>();
            if (!std::isfinite(out[i])) {
                throw std::runtime_error("a node has an invalid position");
            }
        }
        return out;
    }

    static Placement PlacementOf(const json& node) {
        Placement place;
        if (node.contains("matrix")) {
            const auto m = NumbersOf(node.at("matrix"), 16);
            return {{m[0], m[1], m[2]}, {m[4], m[5], m[6]}, {m[8], m[9], m[10]}, {m[12], m[13], m[14]}};
        }
        if (node.contains("rotation")) {
            const auto q = NumbersOf(node.at("rotation"), 4);
            const double x = q[0], y = q[1], z = q[2], w = q[3];
            place.x = {1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w)};
            place.y = {2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w)};
            place.z = {2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)};
        }
        if (node.contains("scale")) {
            const auto s = NumbersOf(node.at("scale"), 3);
            place = place * Placement{{s[0], 0, 0}, {0, s[1], 0}, {0, 0, s[2]}, {}};
        }
        if (node.contains("translation")) {
            const auto t = NumbersOf(node.at("translation"), 3);
            place.offset = {t[0], t[1], t[2]};
        }
        return place;
    }

    void AddNode(std::size_t root, const Placement& outer) {
        std::vector<std::pair<std::size_t, Placement>> open{{root, outer}};
        while (!open.empty()) {
            const auto [index, parent] = open.back();
            open.pop_back();
            const auto& node = gltf_.at("nodes").at(index);
            if (std::exchange(visited_.at(index), char{1}) != 0) {
                throw std::runtime_error("a node is used twice");
            }
            const Placement place = parent * PlacementOf(node);
            if (node.contains("mesh")) {
                AddMesh(Unsigned(node, "mesh"), place, node.value("name", std::string()));
            }
            const auto children = node.value("children", json::array());
            for (auto child = children.rbegin(); child != children.rend(); ++child) {
                open.emplace_back(IndexOf(*child), place);
            }
        }
    }

    /// Every comparison is written so that it cannot overflow.
    Numbers Resolve(std::size_t index, std::size_t elementSize) const {
        const auto& accessor = gltf_.at("accessors").at(index);
        if (accessor.contains("sparse")) {
            throw std::runtime_error("sparse data is not supported");
        }
        const auto& view = gltf_.at("bufferViews").at(Unsigned(accessor, "bufferView"));
        const Bytes& buffer = buffers_.at(Unsigned(view, "buffer", 0));
        const std::size_t viewOffset = Unsigned(view, "byteOffset", 0);
        const std::size_t viewLength = Unsigned(view, "byteLength");
        if (viewOffset > buffer.size() || viewLength > buffer.size() - viewOffset) {
            throw std::runtime_error("buffer view is outside the data");
        }
        const std::size_t offset = Unsigned(accessor, "byteOffset", 0);
        Numbers out;
        out.count = Unsigned(accessor, "count");
        out.stride = Unsigned(view, "byteStride", elementSize);
        if (out.count == 0 || out.stride < elementSize) {
            throw std::runtime_error("accessor has no elements or an invalid stride");
        }
        if (offset > viewLength || elementSize > viewLength - offset ||
            out.count - 1 > (viewLength - offset - elementSize) / out.stride) {
            throw std::runtime_error("accessor is outside its buffer view");
        }
        out.data = buffer.data() + viewOffset + offset;
        return out;
    }

    void AddMesh(std::size_t index, const Placement& place, const std::string& name) {
        const auto& source = gltf_.at("meshes").at(index);
        MeshPart part;
        part.name = name.empty() ? source.value("name", std::string()) : name;
        for (const auto& primitive : source.at("primitives")) {
            AddPrimitive(primitive, part.mesh);
        }
        if (!part.mesh.corners.empty()) {
            Place(part.mesh, place);
            parts_.push_back(std::move(part));
        }
    }

    void AddPrimitive(const json& primitive, kernel::Triangles& mesh) {
        const std::size_t mode = Unsigned(primitive, "mode", 4);
        constexpr std::size_t kTriangles = 4;
        constexpr std::size_t kStrip = 5;
        constexpr std::size_t kFan = 6;
        if (mode < kTriangles || mode > kFan) {
            return; // Points and lines
        }
        const std::size_t positions = Unsigned(primitive.at("attributes"), "POSITION");
        const auto& accessor = gltf_.at("accessors").at(positions);
        if (Unsigned(accessor, "componentType") != kFloat || accessor.at("type") != "VEC3") {
            throw std::runtime_error("positions must be VEC3 floats");
        }
        const Numbers points = Resolve(positions, 3 * sizeof(float));
        const auto indices = IndicesOf(primitive, points.count);
        if (mode == kTriangles && indices.size() % 3 != 0) {
            throw std::runtime_error("index count is not a multiple of 3");
        }
        triangles_ += indices.size() / (mode == kTriangles ? 3 : 1);
        if (triangles_ > kMostTriangles || mesh.points.size() + points.count > std::numeric_limits<std::uint32_t>::max()) {
            throw std::runtime_error("the file has too many triangles");
        }

        const auto base = static_cast<std::uint32_t>(mesh.points.size());
        for (std::size_t i = 0; i < points.count; ++i) {
            std::array<float, 3> p{};
            std::memcpy(p.data(), points.data + i * points.stride, sizeof(p));
            if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2])) {
                throw std::runtime_error("position is not a finite number");
            }
            mesh.points.push_back({p[0], p[1], p[2]});
        }
        const auto add = [&](std::size_t a, std::size_t b, std::size_t c) {
            mesh.corners.push_back({base + indices[a], base + indices[b], base + indices[c]});
        };
        for (std::size_t i = 0; mode == kTriangles && i < indices.size(); i += 3) {
            add(i, i + 1, i + 2);
        }
        for (std::size_t i = 0; mode == kStrip && i + 2 < indices.size(); ++i) {
            add(i, i + 1 + i % 2, i + 2 - i % 2);
        }
        for (std::size_t i = 1; mode == kFan && i + 1 < indices.size(); ++i) {
            add(0, i, i + 1);
        }
    }

    std::vector<std::uint32_t> IndicesOf(const json& primitive, std::size_t pointCount) const {
        std::vector<std::uint32_t> out;
        if (!primitive.contains("indices")) {
            out.resize(pointCount);
            for (std::size_t i = 0; i < pointCount; ++i) {
                out[i] = static_cast<std::uint32_t>(i);
            }
            return out;
        }
        const std::size_t accessor = Unsigned(primitive, "indices");
        std::size_t size = 0;
        switch (Unsigned(gltf_.at("accessors").at(accessor), "componentType")) {
        case 5121: size = 1; break;
        case 5123: size = 2; break;
        case 5125: size = 4; break;
        default: throw std::runtime_error("unsupported index componentType");
        }
        const Numbers indices = Resolve(accessor, size);
        out.reserve(indices.count);
        for (std::size_t i = 0; i < indices.count; ++i) {
            std::uint32_t v = 0;
            for (std::size_t k = 0; k < size; ++k) {
                v |= std::uint32_t{indices.data[i * indices.stride + k]} << (8U * k);
            }
            if (v >= pointCount) {
                throw std::runtime_error("index refers to a vertex that does not exist");
            }
            out.push_back(v);
        }
        return out;
    }

    const json& gltf_;
    std::filesystem::path folder_;
    std::vector<Bytes> buffers_;
    std::vector<char> visited_;
    std::vector<MeshPart> parts_;
    std::size_t triangles_ = 0;
};

/// Splits a GLB into its JSON text and its data.
std::string SplitGlb(const Bytes& file, std::optional<Bytes>& data) {
    if (file.size() < 20 || ReadLe32(file, 4) != 2U) {
        throw std::runtime_error("this is not a GLB file of version 2");
    }
    std::string text;
    for (std::size_t offset = 12; offset + 8 <= file.size();) {
        const std::uint32_t length = ReadLe32(file, offset);
        const std::uint32_t type = ReadLe32(file, offset + 4);
        offset += 8;
        if (length > file.size() - offset) {
            throw std::runtime_error("the file is cut off");
        }
        const auto start = file.begin() + static_cast<std::ptrdiff_t>(offset);
        if (type == kJsonChunk && text.empty()) {
            text.assign(start, start + static_cast<std::ptrdiff_t>(length));
        } else if (type == kBinaryChunk && !data) {
            data.emplace(start, start + static_cast<std::ptrdiff_t>(length));
        }
        offset += length;
    }
    return text;
}

/// Collects the data of a GLB and describes it.
class GlbWriter {
public:
    json accessors = json::array();
    json views = json::array();
    Bytes data;

    /// Returns the index of the new accessor.
    std::size_t Add(const std::vector<std::array<float, 3>>& values, bool withRange) {
        json accessor = {{"componentType", kFloat}, {"count", values.size()}, {"type", "VEC3"}};
        if (withRange) {
            auto low = values.front();
            auto high = values.front();
            for (const auto& v : values) {
                for (std::size_t i = 0; i < 3; ++i) {
                    low[i] = std::min(low[i], v[i]);
                    high[i] = std::max(high[i], v[i]);
                }
            }
            accessor["min"] = low;
            accessor["max"] = high;
        }
        return Add(values.data(), values.size() * sizeof(values.front()), 34962, std::move(accessor));
    }
    std::size_t Add(const std::vector<std::array<std::uint32_t, 3>>& triangles) {
        return Add(triangles.data(), triangles.size() * sizeof(triangles.front()), 34963,
                   {{"componentType", 5125}, {"count", triangles.size() * 3}, {"type", "SCALAR"}});
    }

private:
    std::size_t Add(const void* bytes, std::size_t size, int target, json accessor) {
        const std::size_t offset = data.size(); // Everything written is a multiple of 4 bytes.
        data.resize(offset + size);
        std::memcpy(data.data() + offset, bytes, size);
        accessor["bufferView"] = views.size();
        views.push_back({{"buffer", 0}, {"byteOffset", offset}, {"byteLength", size}, {"target", target}});
        accessors.push_back(std::move(accessor));
        return accessors.size() - 1;
    }
};

} // namespace

namespace {

/// glTF has colors as amounts of light.
ColorRGBA Linear(const ColorRGBA& color) {
    const auto light = [](double shown) { return shown <= 0.04045 ? shown / 12.92 : std::pow((shown + 0.055) / 1.055, 2.4); };
    return {light(color.r), light(color.g), light(color.b), color.a};
}

} // namespace

kernel::Result<bool> IoPipeline::ExportGltf(
    const AssemblyDocument& doc, const std::filesystem::path& path, const MeshOptions& options) {
    using Res = kernel::Result<bool>;
    const auto parts = TessellateParts(doc, options);
    if (parts.empty()) {
        return Res::Failure("ExportGltf: assembly has no geometry");
    }
    GlbWriter glb;
    json meshes = json::array();
    json materials = json::array();
    // The first node turns the model from millimeters with Z up into meters with Y up.
    json nodes = json::array({{{"name", doc.name},
                               {"matrix", {0.001, 0, 0, 0, 0, 0, -0.001, 0, 0, 0.001, 0, 0, 0, 0, 0, 1}},
                               {"children", json::array()}}});
    for (const auto& part : parts) {
        const ColorRGBA color = part.color ? Linear(*part.color) : ColorRGBA{};
        materials.push_back({{"name", part.name},
                             {"pbrMetallicRoughness",
                              {{"baseColorFactor", {color.r, color.g, color.b, color.a}},
                               {"metallicFactor", 0.15},
                               {"roughnessFactor", 0.55}}}});
        const auto indices = glb.Add(part.mesh.triangles);
        const auto positions = glb.Add(part.mesh.positions, true);
        const auto normals = glb.Add(part.mesh.normals, false);
        nodes[0]["children"].push_back(nodes.size());
        nodes.push_back({{"name", part.name}, {"mesh", meshes.size()}});
        meshes.push_back({{"name", part.name},
                          {"primitives", json::array({{{"attributes", {{"POSITION", positions}, {"NORMAL", normals}}},
                                                       {"indices", indices},
                                                       {"material", materials.size() - 1}}})}});
    }
    const json gltf = {{"asset", {{"version", "2.0"}, {"generator", "SPARK3D"}}},
                       {"scene", 0},
                       {"scenes", json::array({{{"nodes", {0}}}})},
                       {"nodes", nodes},
                       {"materials", materials},
                       {"meshes", meshes},
                       {"buffers", json::array({{{"byteLength", glb.data.size()}}})},
                       {"bufferViews", glb.views},
                       {"accessors", glb.accessors}};
    std::string text = gltf.dump(-1, ' ', false, json::error_handler_t::replace);
    text.resize((text.size() + 3) / 4 * 4, ' ');
    const std::size_t total = 12 + 8 + text.size() + 8 + glb.data.size();
    if (total > std::numeric_limits<std::uint32_t>::max()) {
        return Res::Failure("ExportGltf: the model is too large for one file");
    }
    std::string start;
    AppendLe32(start, kGlbMagic);
    AppendLe32(start, 2U);
    AppendLe32(start, static_cast<std::uint32_t>(total));
    AppendLe32(start, static_cast<std::uint32_t>(text.size()));
    AppendLe32(start, kJsonChunk);
    start += text;
    AppendLe32(start, static_cast<std::uint32_t>(glb.data.size()));
    AppendLe32(start, kBinaryChunk);

    std::ofstream file;
    if (auto opened = OpenForWriting(path, file); !opened) {
        return opened;
    }
    file.write(start.data(), static_cast<std::streamsize>(start.size()));
    file.write(reinterpret_cast<const char*>(glb.data.data()), static_cast<std::streamsize>(glb.data.size()));
    return FinishWriting(file);
}

kernel::Result<std::vector<MeshPart>> ReadGltf(const std::filesystem::path& path) {
    using Res = kernel::Result<std::vector<MeshPart>>;
    try {
        const Bytes file = ReadWholeFile(path);
        std::optional<Bytes> data;
        const bool isGlb = file.size() >= 4 && ReadLe32(file, 0) == kGlbMagic;
        const std::string text = isGlb ? SplitGlb(file, data) : std::string(file.begin(), file.end());
        const json gltf = package::IsTooDeep(text) ? json() : json::parse(text, nullptr, false);
        if (!gltf.is_object()) {
            return Res::Failure("ImportGltf: this is not a glTF file");
        }
        auto parts = GltfReader(gltf, std::move(data), path.parent_path()).Read();
        return parts.empty() ? Res::Failure("ImportGltf: the file has no triangles") : Res::Success(std::move(parts));
    } catch (const std::exception& ex) {
        return Res::Failure(std::string("ImportGltf: ") + ex.what());
    }
}

kernel::Result<TriangleMesh> IoPipeline::ImportGltf(const std::filesystem::path& path) {
    return Combined(ReadGltf(path));
}

} // namespace spark3d::io
