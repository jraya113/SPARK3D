#pragma once

#include <QString>

namespace spark3d::ui::desktop {

/// Filter of a file dialog for everything that can be opened. SPARK3D documents are optional.
[[nodiscard]] QString OpenFilter(bool withDocuments);

} // namespace spark3d::ui::desktop
