#include "shape_file.hpp"

#include "own_files.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/io/file_formats.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/recognition/shape_signature.hpp"

#include <vector>

namespace spark3d::ui::desktop {

QStringList ShapeFileEndings() {
    return {QStringLiteral(".spark"), QStringLiteral(".sparks"), QStringLiteral(".spark3d"), QStringLiteral(".step"), QStringLiteral(".stp"), QStringLiteral(".iges"), QStringLiteral(".igs"), QStringLiteral(".brep")};
}

std::string DescribeShapeFile(const std::filesystem::path& path) {
    kernel::Result<kernel::Shape> shape;
    const QString name = QString::fromStdU16String(path.filename().u16string());
    if (IsModelFile(name)) {
        shape = document::ReadPartShape(path);
    } else if (const auto read = io::ReadExactFile(path)) {
        std::vector<kernel::Shape> parts;
        for (const auto& part : read.value.roots) {
            parts.push_back(part.shape);
        }
        shape = kernel::MakeCompound(parts);
    }
    if (!shape) {
        return kNoShape;
    }
    const auto made = recognition::DescribeShape(shape.value);
    return made ? recognition::ToText(made.value) : std::string(kNoShape);
}

} // namespace spark3d::ui::desktop
