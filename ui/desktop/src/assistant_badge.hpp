#pragma once

#include <QString>
#include <QTimer>
#include <QWidget>

class QLabel;
class QToolButton;

namespace spark3d::ui::desktop {

class AssistantConnection;

/// Shows in the status bar that AI programs can work on the document, which one does so right now,
/// and a button that stops it. Hidden while the connection is off.
class AssistantBadge final : public QWidget {
    Q_OBJECT

public:
    AssistantBadge(AssistantConnection& connection, QWidget* parent);

private:
    void Update();

    AssistantConnection& connection_;
    QLabel* text_ = nullptr;
    QToolButton* button_ = nullptr;
    QTimer calm_; // Short calls that follow each other count as one piece of work.
    QString program_;
    bool isWorking_ = false;
};

} // namespace spark3d::ui::desktop
