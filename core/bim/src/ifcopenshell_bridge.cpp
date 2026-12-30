#include "spark3d/bim/ifcopenshell_bridge.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <sstream>

namespace spark3d::bim {

namespace {

Vec3 ComputeFaceNormal(const Vec3& a, const Vec3& b, const Vec3& c) noexcept {
    const Vec3 u{b.x - a.x, b.y - a.y, b.z - a.z};
    const Vec3 v{c.x - a.x, c.y - a.y, c.z - a.z};
    Vec3 n{
        u.y * v.z - u.z * v.y,
        u.z * v.x - u.x * v.z,
        u.x * v.y - u.y * v.x,
    };
    const double len = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
    if (len > 1e-12) {
        n.x /= len;
        n.y /= len;
        n.z /= len;
    }
    return n;
}

std::filesystem::path CheckCandidate(const std::filesystem::path& dir, const std::string& exe) {
    if (dir.empty()) return {};
    std::error_code ec;
    const auto p = dir / exe;
    if (std::filesystem::exists(p, ec) && std::filesystem::is_regular_file(p, ec)) {
        return p;
    }
    return {};
}

} // namespace

std::filesystem::path IfcOpenShellBridge::FindIfcConvert(const std::filesystem::path& hintDir) {
#ifdef _WIN32
    const std::string exeName = "IfcConvert.exe";
    const char pathSep = ';';
#else
    const std::string exeName = "IfcConvert";
    const char pathSep = ':';
#endif

    if (auto p = CheckCandidate(hintDir, exeName); !p.empty()) return p;

#ifdef _MSC_VER
    char* envTools = nullptr;
    std::size_t envLen = 0;
    if (_dupenv_s(&envTools, &envLen, "SPARK3D_BIM_TOOLS_DIR") == 0 && envTools) {
        const auto p = CheckCandidate(envTools, exeName);
        std::free(envTools);
        if (!p.empty()) return p;
    }
#else
    if (const char* envTools = std::getenv("SPARK3D_BIM_TOOLS_DIR")) {
        if (auto p = CheckCandidate(envTools, exeName); !p.empty()) return p;
    }
#endif

    if (auto p = CheckCandidate("toolchains", exeName); !p.empty()) return p;

    std::string pathVar;
#ifdef _MSC_VER
    char* rawPath = nullptr;
    std::size_t rawLen = 0;
    if (_dupenv_s(&rawPath, &rawLen, "PATH") == 0 && rawPath) {
        pathVar = rawPath;
        std::free(rawPath);
    }
#else
    if (const char* rawPath = std::getenv("PATH")) {
        pathVar = rawPath;
    }
#endif
    std::istringstream iss(pathVar);
    std::string entry;
    while (std::getline(iss, entry, pathSep)) {
        if (auto p = CheckCandidate(entry, exeName); !p.empty()) return p;
    }
    return {};
}

Result<RenderScene> IfcOpenShellBridge::LoadComplexIfcViaIfcConvert(
    const std::filesystem::path& ifcPath,
    const std::filesystem::path& tempObjPath,
    const std::filesystem::path& ifcConvertHintDir) {
    const auto exe = FindIfcConvert(ifcConvertHintDir);
    if (exe.empty()) {
        return Result<RenderScene>::Failure(
            "IfcConvert executable not found (install IfcOpenShell or set SPARK3D_BIM_TOOLS_DIR).");
    }
    std::error_code ec;
    if (!std::filesystem::exists(ifcPath, ec)) {
        return Result<RenderScene>::Failure("IFC file does not exist: " + ifcPath.string());
    }
    const std::string cmd = "\"" + exe.string() + "\" -y \"" + ifcPath.string() + "\" \"" +
                            tempObjPath.string() + "\"";
    const int rc = std::system(cmd.c_str());
    if (rc != 0) {
        return Result<RenderScene>::Failure(
            "IfcConvert failed with exit code " + std::to_string(rc));
    }
    return LoadObjFileToScene(tempObjPath);
}

Result<RenderScene> IfcOpenShellBridge::ParseObjToScene(const std::string& objText) {
    std::vector<Vec3> positions;
    RenderScene scene;
    RenderMeshNode current;
    current.globalId = "OBJ_ROOT";
    current.name = "OBJ Root";
    current.color = {0.76f, 0.78f, 0.82f, 1.0f};
    bool hasFaces = false;

    auto flushCurrent = [&]() {
        if (!hasFaces) return;
        double minX = std::numeric_limits<double>::max();
        double minY = minX, minZ = minX;
        double maxX = std::numeric_limits<double>::lowest();
        double maxY = maxX, maxZ = maxX;
        for (const auto& v : current.vertices) {
            minX = std::min(minX, v.position.x);
            minY = std::min(minY, v.position.y);
            minZ = std::min(minZ, v.position.z);
            maxX = std::max(maxX, v.position.x);
            maxY = std::max(maxY, v.position.y);
            maxZ = std::max(maxZ, v.position.z);
        }
        current.clippedBounds = {{minX, minY, minZ}, {maxX, maxY, maxZ}};
        scene.totalVertices += current.vertices.size();
        scene.totalTriangles += current.indices.size() / 3;
        scene.nodes.push_back(std::move(current));
        current = RenderMeshNode{};
        current.color = {0.76f, 0.78f, 0.82f, 1.0f};
        hasFaces = false;
    };

    std::istringstream iss(objText);
    std::string line;
    while (std::getline(iss, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream ls(line);
        std::string tok;
        ls >> tok;
        if (tok == "o" || tok == "g") {
            flushCurrent();
            std::string name;
            ls >> name;
            current.globalId = name.empty() ? "OBJ_PART" : name;
            current.name = current.globalId;
        } else if (tok == "v") {
            Vec3 p{};
            ls >> p.x >> p.y >> p.z;
            positions.push_back(p);
        } else if (tok == "f") {
            std::vector<std::size_t> fidx;
            std::string vtok;
            while (ls >> vtok) {
                const auto slash = vtok.find('/');
                const std::string num = (slash == std::string::npos) ? vtok : vtok.substr(0, slash);
                if (num.empty()) continue;
                const int raw = std::stoi(num);
                const std::size_t idx = (raw > 0)
                                            ? static_cast<std::size_t>(raw - 1)
                                            : static_cast<std::size_t>(static_cast<long long>(positions.size()) + raw);
                if (idx < positions.size()) {
                    fidx.push_back(idx);
                }
            }
            for (std::size_t i = 1; i + 1 < fidx.size(); ++i) {
                const Vec3& a = positions[fidx[0]];
                const Vec3& b = positions[fidx[i]];
                const Vec3& c = positions[fidx[i + 1]];
                const Vec3 n = ComputeFaceNormal(a, b, c);
                const auto base = static_cast<std::uint32_t>(current.vertices.size());
                current.vertices.push_back({a, n});
                current.vertices.push_back({b, n});
                current.vertices.push_back({c, n});
                current.indices.push_back(base);
                current.indices.push_back(base + 1);
                current.indices.push_back(base + 2);
                hasFaces = true;
            }
        }
    }
    flushCurrent();

    if (scene.nodes.empty()) {
        return Result<RenderScene>::Failure("OBJ contains no valid triangle faces.");
    }

    double minX = std::numeric_limits<double>::max();
    double minY = minX, minZ = minX;
    double maxX = std::numeric_limits<double>::lowest();
    double maxY = maxX, maxZ = maxX;
    for (const auto& n : scene.nodes) {
        minX = std::min(minX, n.clippedBounds.min.x);
        minY = std::min(minY, n.clippedBounds.min.y);
        minZ = std::min(minZ, n.clippedBounds.min.z);
        maxX = std::max(maxX, n.clippedBounds.max.x);
        maxY = std::max(maxY, n.clippedBounds.max.y);
        maxZ = std::max(maxZ, n.clippedBounds.max.z);
    }
    scene.bounds = {{minX, minY, minZ}, {maxX, maxY, maxZ}};
    return Result<RenderScene>::Success(std::move(scene));
}

Result<RenderScene> IfcOpenShellBridge::LoadObjFileToScene(const std::filesystem::path& objPath) {
    std::ifstream ifs(objPath);
    if (!ifs) {
        return Result<RenderScene>::Failure("Failed to open OBJ file: " + objPath.string());
    }
    std::ostringstream buf;
    buf << ifs.rdbuf();
    return ParseObjToScene(buf.str());
}

} // namespace spark3d::bim
