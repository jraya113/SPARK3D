#include "new_parts.hpp"

#include "document_address.hpp"
#include "file_path.hpp"
#include "picked_file.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/file_contents.hpp"
#include "spark3d/package/documents.hpp"

namespace spark3d::ui::desktop {

NewParts SaveParts(const BuilderWork& work, const QString& assembly, document::LengthUnit unit) {
    NewParts out;
    for (std::size_t i = 0; i < work.Parts().size() && out.error.empty(); ++i) {
        auto state = work.Parts()[i];
        document::SetUnit(state, unit);
        const QString file = NewPlaceIn(assembly, package::Kind::Part, QString::fromStdString(package::FitName(work.Design().parts[i].name)));
        const auto saved = WritePickedFile(file, [&](const auto& path) { return document::SaveDocument(state, path); });
        if (saved) {
            out.files << file;
        } else {
            out.error = saved.error;
        }
    }
    if (!out.error.empty()) {
        RemoveParts(out.files);
        out.files.clear();
    }
    return out;
}

void RemoveParts(const QStringList& files) {
    for (qsizetype i = files.size(); i-- > 0;) {
        // Nothing else has seen them. What stays only takes room.
        static_cast<void>(WritePickedFile(files[i], [](const auto& path) { return document::RemoveFromFile(document::ComponentFileName(path)); }));
    }
}

} // namespace spark3d::ui::desktop
