#include "beside.hpp"

namespace spark3d::ui::desktop {

QThreadPool& ModelThreads() {
    static QPointer<QThreadPool> threads;
    if (!threads) {
        constexpr uint kStackSize = 64 * 1024 * 1024; // Reading a model can go deep.
        threads = new QThreadPool(QCoreApplication::instance());
        threads->setMaxThreadCount(2);
        threads->setStackSize(kStackSize);
    }
    return *threads;
}

} // namespace spark3d::ui::desktop
