#pragma once

#include <QWidget>

class QCheckBox;
class QListWidget;

namespace spark3d::ui::desktop {

/// The part of the AI Assistant window that says where AI programs may write files. Changes count at once.
class AssistantFolders final : public QWidget {
    Q_OBJECT

public:
    explicit AssistantFolders(QWidget* parent);

private:
    void Save() const;

    QListWidget* folders_ = nullptr;
    QCheckBox* mayReplace_ = nullptr;
};

} // namespace spark3d::ui::desktop
