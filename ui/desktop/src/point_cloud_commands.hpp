#pragma once

#include <QObject>
#include <QString>

#include <map>
#include <memory>
#include <optional>
#include <string>

class QMenu;
class QTreeWidgetItem;

namespace spark3d::document {
struct PointCloudLink;
}

namespace spark3d::io {
struct PointCloud;
}

namespace spark3d::ui::desktop {

class DesktopWorkspace;

/// Point clouds beside the model.
class PointCloudCommands final : public QObject {
    Q_OBJECT

public:
    explicit PointCloudCommands(DesktopWorkspace& workspace)
        : workspace_(workspace) {}

    /// Draws the clouds of the document, with `draft` in place of the one with its ID. Reads those that are missing.
    void ShowPointClouds(const document::PointCloudLink* draft = nullptr);
    void OnAttachPointCloud();
    /// Asks where the cloud lies, and stores it.
    void EditPointCloud(document::PointCloudLink link, bool isNew);
    void AddPointCloudRows(QTreeWidgetItem* root);
    [[nodiscard]] std::optional<document::PointCloudLink> PointCloudOf(const QTreeWidgetItem* item) const;
    bool AddPointCloudActions(QMenu& menu, const QTreeWidgetItem* item);

private:
    /// Reads the file unless that was done before. Null when it cannot be used, which the user is told.
    std::shared_ptr<const io::PointCloud> PointsOf(const std::string& file);
    /// Puts another cloud in place of the one with this ID, or removes it.
    void ChangePointCloud(int id, const std::optional<document::PointCloudLink>& to, const QString& done);

    DesktopWorkspace& workspace_;
    std::map<std::string, std::shared_ptr<const io::PointCloud>> loadedClouds_; // By file. Null: it cannot be read
    bool readsClouds_ = false;
};

} // namespace spark3d::ui::desktop
