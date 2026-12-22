#include "mesh_parts.hpp"
#include "spark3d/io/io_pipeline.hpp"
#include "text_parsing.hpp"

#include <cstdint>
#include <fstream>
#include <limits>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace spark3d::io {

namespace {

/// Names end at a line break, and some programs also end them at a space.
std::string ObjName(std::string name) {
    for (char& c : name) {
        if (static_cast<unsigned char>(c) <= ' ') {
            c = '_';
        }
    }
    return name.empty() ? "Part" : name;
}

/// All objects of a file count their corners together. Gives each object its own.
MeshPart WithOwnCorners(std::string name, const std::vector<std::array<std::uint32_t, 3>>& triangles,
                        const std::vector<kernel::Vec3>& points) {
    MeshPart part;
    part.name = std::move(name);
    std::unordered_map<std::uint32_t, std::uint32_t> own;
    for (const auto& t : triangles) {
        auto& corners = part.mesh.corners.emplace_back();
        for (std::size_t i = 0; i < 3; ++i) {
            const auto [place, isNew] = own.try_emplace(t[i], static_cast<std::uint32_t>(part.mesh.points.size()));
            if (isNew) {
                part.mesh.points.push_back(points[t[i]]);
            }
            corners[i] = place->second;
        }
    }
    return part;
}

} // namespace

kernel::Result<bool> IoPipeline::ExportObj(
    const AssemblyDocument& doc, const std::filesystem::path& path, const MeshOptions& options) {
    const auto parts = TessellateParts(doc, options);
    if (parts.empty()) {
        return kernel::Result<bool>::Failure("ExportObj: there is no geometry");
    }
    std::ofstream file;
    if (auto opened = OpenForWriting(path, file); !opened) {
        return opened;
    }
    file << "# Exported by SPARK3D, in millimeters\n";
    std::size_t base = 1;
    for (const auto& part : parts) {
        const auto mesh = JoinedTriangles(part.mesh);
        file << "o " << ObjName(part.name) << '\n';
        for (const auto& p : mesh.points) {
            file << "v " << p.x << ' ' << p.y << ' ' << p.z << '\n';
        }
        for (const auto& t : mesh.corners) {
            file << "f " << base + t[0] << ' ' << base + t[1] << ' ' << base + t[2] << '\n';
        }
        base += mesh.points.size();
    }
    return FinishWriting(file);
}

kernel::Result<std::vector<MeshPart>> ReadObj(const std::filesystem::path& path) {
    using Res = kernel::Result<std::vector<MeshPart>>;
    std::ifstream ifs(path);
    if (!ifs || !std::filesystem::is_regular_file(path)) {
        return Res::Failure("ImportObj: unable to open file");
    }
    struct Object {
        std::string name;
        std::vector<std::array<std::uint32_t, 3>> triangles;
    };
    std::vector<kernel::Vec3> points;
    std::vector<Object> objects(1);
    std::string line;
    std::string more;
    for (std::size_t lineNo = 1; std::getline(ifs, line); ++lineNo) {
        const auto at = [lineNo]() { return " at line " + std::to_string(lineNo); };
        // A backslash at the end goes on with the next line.
        for (auto last = line.find_last_not_of(" \t\r"); last != std::string::npos && line[last] == '\\';
             last = line.find_last_not_of(" \t\r")) {
            line.erase(last);
            line += ' ';
            if (!std::getline(ifs, more)) {
                break;
            }
            ++lineNo;
            line += more;
        }
        const std::string_view text = std::string_view(line).substr(0, line.find('#'));
        auto fields = detail::SplitFields(text);
        if (fields.empty()) {
            continue;
        }
        const std::string_view tag = fields.front();
        if (tag == "v") {
            kernel::Vec3 p;
            double* const values[] = {&p.x, &p.y, &p.z};
            for (std::size_t i = 0; i < 3; ++i) {
                const auto v = i + 1 < fields.size() ? detail::ParseFloat(fields[i + 1]) : std::nullopt;
                if (!v) {
                    return Res::Failure("ImportObj: invalid vertex" + at());
                }
                *values[i] = *v;
            }
            points.push_back(p);
        } else if (tag == "o") {
            objects.push_back({std::string(detail::Trim(detail::Trim(text).substr(1))), {}});
        } else if (tag == "f") {
            fields.erase(fields.begin());
            std::vector<std::uint32_t> corners;
            corners.reserve(fields.size());
            for (const auto field : fields) {
                const auto idx = detail::ParseInt<std::int64_t>(field.substr(0, field.find('/')));
                // Positive indices count from 1; negative ones count back from the latest vertex.
                const std::int64_t zeroBased =
                    !idx ? -1 : (*idx > 0 ? *idx - 1 : static_cast<std::int64_t>(points.size()) + *idx);
                if (!idx || *idx == 0 || zeroBased < 0 || zeroBased > std::numeric_limits<std::uint32_t>::max()) {
                    return Res::Failure("ImportObj: invalid face index" + at());
                }
                corners.push_back(static_cast<std::uint32_t>(zeroBased));
            }
            if (corners.size() < 3) {
                return Res::Failure("ImportObj: face has fewer than 3 vertices" + at());
            }
            for (std::size_t i = 1; i + 1 < corners.size(); ++i) {
                objects.back().triangles.push_back({corners[0], corners[i], corners[i + 1]});
            }
        }
    }
    std::vector<MeshPart> parts;
    for (auto& object : objects) {
        for (const auto& t : object.triangles) {
            if (t[0] >= points.size() || t[1] >= points.size() || t[2] >= points.size()) {
                return Res::Failure("ImportObj: a face refers to a vertex that does not exist");
            }
        }
        if (!object.triangles.empty()) {
            parts.push_back(WithOwnCorners(std::move(object.name), object.triangles, points));
        }
    }
    return parts.empty() ? Res::Failure("ImportObj: the file has no faces") : Res::Success(std::move(parts));
}

kernel::Result<TriangleMesh> IoPipeline::ImportObj(const std::filesystem::path& path) {
    return Combined(ReadObj(path));
}

} // namespace spark3d::io
