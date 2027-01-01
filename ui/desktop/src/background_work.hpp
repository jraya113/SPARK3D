#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <QString>

#include <atomic>
#include <filesystem>
#include <functional>

class QWidget;

namespace spark3d::ui::desktop {

/// Runs `work` on a thread of its own, while a window with a Cancel button says that it is going on.
/// `work` stops when its argument becomes true. The document stays unchanged meanwhile, because the
/// window blocks the others. Returns false when the user canceled.
bool RunInBackground(QWidget* parent, const QString& title, const QString& text, const QString& objectName,
                     const std::function<void(const std::atomic<bool>&)>& work);

/// Runs `work` on a thread of its own and calls `say` when it takes longer than a moment. No window opens, so that the
/// keyboard of a tablet stays. What the user does meanwhile waits. `work` must not use the document.
void WorkAside(const std::function<void()>& work, const std::function<void()>& say);

/// Lets `write` create the file that the user picked to save, on a thread of its own like RunInBackground. It cannot
/// be canceled, because that would leave half a file. The window only comes when it takes longer than a moment.
/// `write` must not use the document: collect what it needs before.
[[nodiscard]] kernel::Result<bool> WriteInBackground(
    QWidget* parent, const QString& title, const QString& file,
    const std::function<kernel::Result<bool>(const std::filesystem::path&)>& write);

} // namespace spark3d::ui::desktop
