#include "embedded_model.hpp"

#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/process/temporary_folder.hpp"

#include <TopAbs_ShapeEnum.hxx>
#include <TopExp_Explorer.hxx>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <utility>
#include <vector>

namespace spark3d::presentation {

namespace {

std::string Base64Encode(const std::vector<std::uint8_t>& data) {
    static constexpr char kTable[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((data.size() + 2U) / 3U) * 4U);
    std::size_t i = 0;
    while (i + 3 <= data.size()) {
        const std::uint32_t n =
            (static_cast<std::uint32_t>(data[i]) << 16) |
            (static_cast<std::uint32_t>(data[i + 1]) << 8) |
            static_cast<std::uint32_t>(data[i + 2]);
        out.push_back(kTable[(n >> 18) & 63U]);
        out.push_back(kTable[(n >> 12) & 63U]);
        out.push_back(kTable[(n >> 6) & 63U]);
        out.push_back(kTable[n & 63U]);
        i += 3;
    }
    if (i < data.size()) {
        const std::uint32_t n =
            (static_cast<std::uint32_t>(data[i]) << 16) |
            ((i + 1 < data.size()) ? (static_cast<std::uint32_t>(data[i + 1]) << 8) : 0U);
        out.push_back(kTable[(n >> 18) & 63U]);
        out.push_back(kTable[(n >> 12) & 63U]);
        out.push_back((i + 1 < data.size()) ? kTable[(n >> 6) & 63U] : '=');
        out.push_back('=');
    }
    return out;
}

bool HasFaces(const std::vector<io::AssemblyNode>& nodes) {
    return std::any_of(nodes.begin(), nodes.end(), [](const io::AssemblyNode& node) {
        const auto& shape = kernel::OcctShape(node.shape);
        return (!shape.IsNull() && TopExp_Explorer(shape, TopAbs_FACE).More()) || HasFaces(node.children);
    });
}

kernel::Result<std::vector<std::uint8_t>> ReadFile(const std::filesystem::path& path) {
    using Out = kernel::Result<std::vector<std::uint8_t>>;
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const std::streamoff size = file ? static_cast<std::streamoff>(file.tellg()) : -1;
    if (size <= 0) {
        return Out::Failure("The model for the page could not be read back");
    }
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    file.seekg(0, std::ios::beg);
    if (!file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size))) {
        return Out::Failure("The model for the page could not be read back");
    }
    return Out::Success(std::move(bytes));
}

} // namespace

kernel::Result<std::string> EmbeddedModel(const io::AssemblyDocument& assembly, double linearDeflection) {
    using Out = kernel::Result<std::string>;
    if (!HasFaces(assembly.roots)) {
        return Out::Success({});
    }
    const process::TemporaryFolder folder("spark3d_page_");
    if (folder.Path().empty()) {
        return Out::Failure("The folder for temporary files cannot be written to");
    }
    const auto path = folder.Path() / "model.glb";
    if (const auto written = io::IoPipeline::ExportGltf(assembly, path, {linearDeflection}); !written) {
        return Out::Failure(written.error);
    }
    const auto bytes = ReadFile(path);
    return bytes ? Out::Success(Base64Encode(bytes.value)) : Out::Failure(bytes.error);
}

} // namespace spark3d::presentation
