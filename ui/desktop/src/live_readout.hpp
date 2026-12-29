#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <QThreadPool>
#include <QTimer>
#include <QToolButton>

#include <atomic>
#include <functional>
#include <memory>
#include <vector>

namespace spark3d::ui::desktop {

/// The sizes of what is selected, in the status bar, without a command. A click copies them.
class LiveReadout final : public QToolButton {
    Q_OBJECT

public:
    /// `selected` gives the items to measure, or none while a command, a sketch or another page is open.
    LiveReadout(const document::ICommandSession& session, std::function<std::vector<viewport::SelectionInfo>()> selected, QWidget* parent);
    ~LiveReadout() override;

    /// Call after anything that `selected` depends on has changed. Measures a moment later, when no other change follows.
    void Update();

    /// All sizes, also when the button has no room for them.
    [[nodiscard]] const QString& Sizes() const noexcept { return sizes_; }

signals:
    void Copied(const QString& message);

private:
    void Measure();
    void Show(const QString& sizes);

    const document::ICommandSession& session_;
    std::function<std::vector<viewport::SelectionInfo>()> selected_;
    QTimer wait_;
    QThreadPool worker_; // One thread. Curved faces can take a while
    std::shared_ptr<std::atomic<unsigned>> newest_; // Number of the last request. Older ones no longer count
    QString sizes_;
};

} // namespace spark3d::ui::desktop
