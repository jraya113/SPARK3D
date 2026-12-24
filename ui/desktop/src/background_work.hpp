#pragma once

#include <QString>

#include <atomic>
#include <functional>

class QWidget;

namespace spark3d::ui::desktop {

/// Runs `work` on a thread of its own, while a window with a Cancel button says that it is going on.
/// `work` stops when its argument becomes true. The document stays unchanged meanwhile, because the
/// window blocks the others. Returns false when the user canceled.
bool RunInBackground(QWidget* parent, const QString& title, const QString& text, const QString& objectName,
                     const std::function<void(const std::atomic<bool>&)>& work);

} // namespace spark3d::ui::desktop
