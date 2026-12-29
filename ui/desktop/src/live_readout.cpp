#include "live_readout.hpp"

#include "spark3d/document/length_unit.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QApplication>
#include <QClipboard>

#include <algorithm>

namespace spark3d::ui::desktop {

namespace {

constexpr int kPause = 60;             // Milliseconds. A window can select many items one after the other
constexpr std::size_t kMostItems = 60; // More take too long and say little
constexpr int kWidestShare = 3;        // Of the window: one part in this many
constexpr int kStackSize = 16 * 1024 * 1024;

} // namespace

LiveReadout::LiveReadout(const document::ICommandSession& session, std::function<std::vector<viewport::SelectionInfo>()> selected, QWidget* parent)
    : QToolButton(parent),
      session_(session),
      selected_(std::move(selected)),
      newest_(std::make_shared<std::atomic<unsigned>>(0)) {
    setObjectName(QStringLiteral("liveReadout"));
    setAutoRaise(true);
    setFocusPolicy(Qt::NoFocus);
    hide();
    worker_.setMaxThreadCount(1);
    worker_.setStackSize(kStackSize);
    wait_.setSingleShot(true);
    wait_.setInterval(kPause);
    connect(&wait_, &QTimer::timeout, this, &LiveReadout::Measure);
    connect(this, &QToolButton::clicked, this, [this]() {
        QApplication::clipboard()->setText(sizes_);
        emit Copied(tr("Copied: %1").arg(sizes_));
    });
}

LiveReadout::~LiveReadout() {
    ++*newest_;
    worker_.waitForDone();
}

void LiveReadout::Update() {
    ++*newest_; // What is being measured is out of date.
    if (selected_().empty()) {
        wait_.stop();
        Show({});
        return;
    }
    wait_.start();
}

void LiveReadout::Measure() {
    const auto items = selected_();
    std::vector<kernel::MeasuredItem> copies;
    if (items.size() <= kMostItems) {
        for (const auto& item : items) {
            // A whole body is not copied, because that takes too long on large models. Its sizes are in Properties.
            const auto found = item.kind == viewport::SelectionKind::Face || item.kind == viewport::SelectionKind::Edge || item.kind == viewport::SelectionKind::Vertex
                                   ? viewport::ItemOf(session_, item)
                                   : std::nullopt;
            auto copy = found ? kernel::CopyForMeasuring(*found) : kernel::Result<kernel::MeasuredItem>{};
            if (!copy) {
                copies.clear();
                break;
            }
            copies.push_back(std::move(copy.value));
        }
    }
    if (copies.empty()) {
        Show({});
        return;
    }
    const unsigned request = ++*newest_;
    worker_.start([this, request, newest = newest_, copies = std::move(copies), unit = document::UnitOf(session_)]() {
        if (*newest != request) {
            return;
        }
        const QString sizes = viewport::SummaryText(copies, unit);
        // The destructor waits for this thread, so the object is still there. Qt drops the call if it goes afterwards.
        QMetaObject::invokeMethod(this, [this, request, sizes]() {
            if (*newest_ == request) {
                Show(sizes);
            }
        }, Qt::QueuedConnection);
    });
}

void LiveReadout::Show(const QString& sizes) {
    sizes_ = sizes;
    const int room = std::max(120, window()->width() / kWidestShare);
    setText(fontMetrics().elidedText(sizes, Qt::ElideRight, room));
    setToolTip(sizes.isEmpty() ? QString() : tr("%1\nClick to copy.").arg(sizes));
    setVisible(!sizes.isEmpty());
}

} // namespace spark3d::ui::desktop
