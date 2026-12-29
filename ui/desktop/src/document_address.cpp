#include "document_address.hpp"

#include "file_path.hpp"
#include "picked_file.hpp"

#include "spark3d/package/documents.hpp"
#ifdef SPARK3D_HAS_PDM
#include "spark3d/services/pdm/workspace.hpp"
#endif

#include <QFileInfo>

namespace spark3d::ui::desktop {

namespace {

QString ToText(const std::filesystem::path& path) {
    return QString::fromStdU16String(path.generic_u16string());
}

} // namespace

QString FileWith(const QString& document) {
    return IsInsideFile(document) ? ToText(package::FileOf(ToPath(document))) : document;
}

QString FolderWith(const QString& document) {
    return QFileInfo(FileWith(document)).absolutePath();
}

bool IsInsideFile(const QString& document) {
    return !IsFileAddress(document) && !package::PlaceOf(ToPath(document)).IsMain();
}

bool IsThere(const QString& document) {
    return IsInsideFile(document) ? package::IsThere(ToPath(document)) : QFileInfo::exists(document);
}

QString NewPlaceIn(const QString& beside, package::Kind kind, const QString& name) {
    const auto file = ToPath(FileWith(beside));
    std::string ignored;
    const auto container = package::Container::Load(file, ignored);
    return ToText(package::AddressOf({file, container.value_or(package::Container()).FreePlace(kind, name.toStdString())}));
}

bool IsInVault([[maybe_unused]] const QString& document) {
#ifdef SPARK3D_HAS_PDM
    return services::pdm::Workspace::Find(ToPath(FileWith(document))).has_value();
#else
    return false;
#endif
}

QString WholeAddress(const QString& document) {
    const auto place = package::PlaceOf(ToPath(document));
    const QString file = QFileInfo(IsFileAddress(document) ? document : ToText(place.file)).canonicalFilePath();
    if (IsFileAddress(document) || place.IsMain() || file.isEmpty()) {
        return file;
    }
    return package::IsThere(ToPath(document)) ? ToText(package::AddressOf({ToPath(file), place.inside})) : QString();
}

} // namespace spark3d::ui::desktop
