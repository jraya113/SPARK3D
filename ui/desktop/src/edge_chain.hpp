#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <QElapsedTimer>
#include <QObject>

#include <vector>

namespace spark3d::ui::desktop {

/// What a double-click on an edge selects: first the edges that go on without a corner, and with each further
/// double-click on the same edge one of its loops.
class EdgeChain final : public QObject {
    Q_OBJECT

public:
    EdgeChain(const document::ICommandSession& session, QObject* parent) : QObject(parent), session_(session) {}

    /// The clicked edge is the last item. `wholeLoop` goes straight to the first loop.
    [[nodiscard]] std::vector<viewport::SelectionInfo> Next(const viewport::SelectionInfo& edge, bool wholeLoop);

private:
    const document::ICommandSession& session_;
    viewport::SelectionInfo last_;
    std::size_t step_ = 0;
    QElapsedTimer since_;
};

} // namespace spark3d::ui::desktop
