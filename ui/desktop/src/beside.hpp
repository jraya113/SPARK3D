#pragma once

#include <QCoreApplication>
#include <QPointer>
#include <QThreadPool>

#include <memory>
#include <type_traits>
#include <utility>

namespace spark3d::ui::desktop {

/// Threads for work on models that can take minutes. No window waits for them when it closes.
[[nodiscard]] QThreadPool& ModelThreads();

/// Does `work` on one of these threads and hands what it returns to `show`, unless `owner` is gone by then. So `work` must not
/// use the owner, and must not throw.
template <typename Work, typename Show>
void DoBeside(QObject& owner, Work work, Show show) {
    using Result = std::invoke_result_t<Work>;
    // A pointer to an object of this thread, which the other thread only carries back.
    auto back = std::make_shared<std::pair<QPointer<QObject>, Show>>(&owner, std::move(show));
    ModelThreads().start([work = std::move(work), back = std::move(back)]() mutable {
        auto result = std::make_shared<Result>(work());
        auto* program = QCoreApplication::instance();
        if (!program) {
            return; // The program ends.
        }
        QMetaObject::invokeMethod(program, [back = std::move(back), result = std::move(result)]() {
            if (back->first) {
                back->second(*result);
            }
        }, Qt::QueuedConnection);
    });
}

} // namespace spark3d::ui::desktop
