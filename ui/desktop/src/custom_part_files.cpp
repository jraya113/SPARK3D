#include "custom_part_files.hpp"

#include "file_path.hpp"
#include "settings.hpp"

#include <QFileInfo>

namespace spark3d::ui::desktop {

namespace {
constexpr const char* kPlace = "contentCenter/folder";
constexpr const char* kLast = "contentCenter/last";
} // namespace

QString CustomPartsPlace() {
    const QString chosen = Settings().value(QLatin1String(kPlace)).toString();
    return chosen.isEmpty() ? QFileInfo(Settings().fileName()).absolutePath() + QStringLiteral("/Content Center") : chosen;
}

void SetCustomPartsPlace(const QString& folder) {
    Settings().setValue(QLatin1String(kPlace), folder);
}

document::CustomPartFolder CustomParts() {
    return document::CustomPartFolder(ToPath(CustomPartsPlace()));
}

QString LastCustomPart() {
    return Settings().value(QLatin1String(kLast)).toString();
}

void SetLastCustomPart(const QString& file) {
    Settings().setValue(QLatin1String(kLast), file);
}

} // namespace spark3d::ui::desktop
