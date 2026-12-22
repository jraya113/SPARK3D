#include "mesh_parts.hpp"
#include "spark3d/io/io_pipeline.hpp"
#include "text_parsing.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::io {

namespace {

enum class Number { Int8, UInt8, Int16, UInt16, Int32, UInt32, Float32, Float64 };

std::optional<Number> NumberType(std::string_view name) {
    struct Name {
        std::string_view text;
        Number type;
    };
    static constexpr Name kNames[] = {
        {"char", Number::Int8},     {"int8", Number::Int8},      {"uchar", Number::UInt8},   {"uint8", Number::UInt8},
        {"short", Number::Int16},   {"int16", Number::Int16},    {"ushort", Number::UInt16}, {"uint16", Number::UInt16},
        {"int", Number::Int32},     {"int32", Number::Int32},    {"uint", Number::UInt32},   {"uint32", Number::UInt32},
        {"float", Number::Float32}, {"float32", Number::Float32}, {"double", Number::Float64}, {"float64", Number::Float64}};
    const auto* const it =
        std::find_if(std::begin(kNames), std::end(kNames), [name](const Name& n) { return n.text == name; });
    return it == std::end(kNames) ? std::nullopt : std::optional(it->type);
}

std::size_t SizeOf(Number type) {
    switch (type) {
    case Number::Int8:
    case Number::UInt8: return 1;
    case Number::Int16:
    case Number::UInt16: return 2;
    case Number::Int32:
    case Number::UInt32:
    case Number::Float32: return 4;
    case Number::Float64: return 8;
    }
    return 0;
}

struct Property {
    std::string name;
    Number type = Number::Float32;
    std::optional<Number> countType; // Only for lists
};

struct Element {
    std::string name;
    std::size_t count = 0;
    std::vector<Property> properties;
};

/// Reads the numbers after the header, one by one.
class NumberReader {
public:
    enum class Format { Ascii, LittleEndian, BigEndian };

    NumberReader(std::istream& in, Format format) : in_(in), format_(format) {}

    std::optional<double> Next(Number type) {
        if (format_ == Format::Ascii) {
            if (!(in_ >> word_)) {
                return std::nullopt;
            }
            return detail::ParseDouble(word_);
        }
        unsigned char bytes[8]{};
        const std::size_t size = SizeOf(type);
        if (!in_.read(reinterpret_cast<char*>(bytes), static_cast<std::streamsize>(size))) {
            return std::nullopt;
        }
        std::uint64_t bits = 0;
        for (std::size_t i = 0; i < size; ++i) {
            const std::size_t place = format_ == Format::LittleEndian ? i : size - 1 - i;
            bits |= std::uint64_t{bytes[i]} << (8U * place);
        }
        const double value = Decode(type, bits);
        return std::isfinite(value) ? std::optional(value) : std::nullopt;
    }

private:
    static double Decode(Number type, std::uint64_t bits) {
        switch (type) {
        case Number::Int8: return static_cast<std::int8_t>(bits);
        case Number::UInt8: return static_cast<std::uint8_t>(bits);
        case Number::Int16: return static_cast<std::int16_t>(bits);
        case Number::UInt16: return static_cast<std::uint16_t>(bits);
        case Number::Int32: return static_cast<std::int32_t>(bits);
        case Number::UInt32: return static_cast<std::uint32_t>(bits);
        case Number::Float32: return std::bit_cast<float>(static_cast<std::uint32_t>(bits));
        case Number::Float64: return std::bit_cast<double>(bits);
        }
        return 0.0;
    }

    std::istream& in_;
    Format format_;
    std::string word_;
};

struct Header {
    NumberReader::Format format = NumberReader::Format::Ascii;
    std::vector<Element> elements;
};

kernel::Result<Header> ReadHeader(std::istream& in) {
    using Res = kernel::Result<Header>;
    const auto bad = [](std::size_t line) {
        return Res::Failure("ImportPly: invalid header at line " + std::to_string(line));
    };
    Header header;
    std::string line;
    if (!std::getline(in, line) || detail::Trim(line) != "ply") {
        return Res::Failure("ImportPly: this is not a PLY file");
    }
    bool hasFormat = false;
    for (std::size_t lineNo = 2; std::getline(in, line); ++lineNo) {
        const auto fields = detail::SplitFields(line);
        if (fields.empty() || fields[0] == "comment" || fields[0] == "obj_info") {
            continue;
        }
        if (fields[0] == "end_header") {
            return hasFormat ? Res::Success(std::move(header)) : bad(lineNo);
        }
        if (fields[0] == "format" && fields.size() >= 2) {
            if (fields[1] == "binary_little_endian") {
                header.format = NumberReader::Format::LittleEndian;
            } else if (fields[1] == "binary_big_endian") {
                header.format = NumberReader::Format::BigEndian;
            } else if (fields[1] != "ascii") {
                return bad(lineNo);
            }
            hasFormat = true;
        } else if (fields[0] == "element" && fields.size() >= 3) {
            const auto count = detail::ParseInt<std::size_t>(fields[2]);
            if (!count) {
                return bad(lineNo);
            }
            header.elements.push_back({std::string(fields[1]), *count, {}});
        } else if (fields[0] == "property" && fields.size() >= 3 && !header.elements.empty()) {
            Property property;
            const bool isList = fields[1] == "list";
            const auto type = NumberType(fields[isList && fields.size() >= 5 ? 3 : 1]);
            property.countType = isList && fields.size() >= 5 ? NumberType(fields[2]) : std::nullopt;
            if (!type || isList != property.countType.has_value()) {
                return bad(lineNo);
            }
            property.type = *type;
            property.name = fields[isList ? 4 : 2];
            header.elements.back().properties.push_back(std::move(property));
        } else {
            return bad(lineNo);
        }
    }
    return Res::Failure("ImportPly: the header has no end");
}

} // namespace

kernel::Result<bool> IoPipeline::ExportPly(
    const AssemblyDocument& doc, const std::filesystem::path& path, const MeshOptions& options) {
    std::vector<MeshPart> parts;
    for (const auto& part : TessellateParts(doc, options)) {
        parts.push_back({part.name, JoinedTriangles(part.mesh)});
    }
    const TriangleMesh mesh = CombineParts(parts);
    if (mesh.Empty()) {
        return kernel::Result<bool>::Failure("ExportPly: there is no geometry");
    }
    std::ofstream file;
    if (auto opened = OpenForWriting(path, file); !opened) {
        return opened;
    }
    file << "ply\nformat binary_little_endian 1.0\ncomment Exported by SPARK3D, in millimeters\n"
         << "element vertex " << mesh.positions.size() << '\n'
         << "property float x\nproperty float y\nproperty float z\n"
         << "element face " << mesh.triangles.size() << '\n'
         << "property list uchar int vertex_indices\nend_header\n";
    std::string bytes;
    bytes.reserve(mesh.positions.size() * 12 + mesh.triangles.size() * 13);
    for (const auto& p : mesh.positions) {
        for (const float v : p) {
            AppendLe32(bytes, std::bit_cast<std::uint32_t>(v));
        }
    }
    for (const auto& t : mesh.triangles) {
        bytes.push_back(3);
        for (const std::uint32_t i : t) {
            AppendLe32(bytes, i);
        }
    }
    file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    return FinishWriting(file);
}

kernel::Result<std::vector<MeshPart>> ReadPly(const std::filesystem::path& path) {
    using Res = kernel::Result<std::vector<MeshPart>>;
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs || !std::filesystem::is_regular_file(path)) {
        return Res::Failure("ImportPly: unable to open file");
    }
    const auto header = ReadHeader(ifs);
    if (!header) {
        return Res::Failure(header.error);
    }
    NumberReader numbers(ifs, header.value.format);
    MeshPart part;
    auto& mesh = part.mesh;
    std::vector<double> list;
    // The counts come from the file, so they never size an allocation up front.
    for (const Element& element : header.value.elements) {
        const bool isVertex = element.name == "vertex";
        const bool isFace = element.name == "face";
        if (element.properties.empty() && element.count > 0) {
            return Res::Failure("ImportPly: the header does not say what a " + element.name + " holds");
        }
        for (std::size_t i = 0; i < element.count; ++i) {
            const auto bad = [&]() {
                return Res::Failure("ImportPly: invalid or missing " + element.name + " " + std::to_string(i + 1));
            };
            kernel::Vec3 p;
            int found = 0;
            for (const Property& property : element.properties) {
                std::size_t count = 1;
                if (property.countType) {
                    const auto n = numbers.Next(*property.countType);
                    if (!n || *n < 0.0 || *n > 1.0e6) {
                        return bad();
                    }
                    count = static_cast<std::size_t>(*n);
                }
                list.clear();
                for (std::size_t k = 0; k < count; ++k) {
                    const auto v = numbers.Next(property.type);
                    if (!v) {
                        return bad();
                    }
                    list.push_back(*v);
                }
                if (isVertex && !property.countType && property.name.size() == 1) {
                    double* const target = property.name == "x"   ? &p.x
                                           : property.name == "y" ? &p.y
                                           : property.name == "z" ? &p.z
                                                                  : nullptr;
                    if (target) {
                        *target = list.front();
                        ++found;
                    }
                } else if (isFace && property.countType &&
                           (property.name == "vertex_indices" || property.name == "vertex_index")) {
                    if (count < 3 || std::any_of(list.begin(), list.end(), [](double v) {
                            return v < 0.0 || v > std::numeric_limits<std::uint32_t>::max() || v != std::floor(v);
                        })) {
                        return bad();
                    }
                    const auto corner = [&list](std::size_t k) { return static_cast<std::uint32_t>(list[k]); };
                    for (std::size_t k = 1; k + 1 < count; ++k) {
                        mesh.corners.push_back({corner(0), corner(k), corner(k + 1)});
                    }
                }
            }
            if (isVertex) {
                if (found != 3) {
                    return Res::Failure("ImportPly: the vertices have no x, y and z");
                }
                mesh.points.push_back(p);
            }
        }
    }
    if (mesh.corners.empty()) {
        return Res::Failure(mesh.points.empty() ? "ImportPly: the file is empty"
                                                : "ImportPly: the file only has points, and no faces between them");
    }
    for (const auto& t : mesh.corners) {
        if (t[0] >= mesh.points.size() || t[1] >= mesh.points.size() || t[2] >= mesh.points.size()) {
            return Res::Failure("ImportPly: a face refers to a vertex that does not exist");
        }
    }
    return Res::Success({std::move(part)});
}

kernel::Result<TriangleMesh> IoPipeline::ImportPly(const std::filesystem::path& path) {
    return Combined(ReadPly(path));
}

} // namespace spark3d::io
