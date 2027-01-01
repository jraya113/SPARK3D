// Shows the points of 3D scanners beside the model.
#include "point_cloud_commands.hpp"

#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "browser_rows.hpp"
#include "document_address.hpp"
#include "file_dialogs.hpp"
#include "file_path.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/ui/desktop/cad_icons.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/point_clouds.hpp"
#include "spark3d/viewport/viewport_widget.hpp"
#include "theme.hpp"

#if defined(SPARK3D_HAS_ANIMATION)
#include "spark3d/io/point_cloud.hpp"
#include "spark3d/viewport/measurement.hpp"
#endif

#include <QComboBox>
#include <QCoreApplication>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QProgressDialog>
#include <QTreeWidget>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

using document::PointCloudLink;

#if defined(SPARK3D_HAS_ANIMATION)

namespace {

constexpr double kReach = 1.0e7;  // How far the cloud may be moved, in mm
constexpr double kFarAway = 1.0e6; // Maps count from places far from here. Such a cloud comes to the origin

struct Unit {
    const char* name;
    double millimeters;
};
constexpr std::array<Unit, 5> kUnits{{{QT_TRANSLATE_NOOP("PointCloud", "Meters"), 1000.0},
                                      {QT_TRANSLATE_NOOP("PointCloud", "Millimeters"), 1.0},
                                      {QT_TRANSLATE_NOOP("PointCloud", "Centimeters"), 10.0},
                                      {QT_TRANSLATE_NOOP("PointCloud", "Inches"), 25.4},
                                      {QT_TRANSLATE_NOOP("PointCloud", "Feet"), 304.8}}};

/// The place of the file that comes to the origin of the document.
kernel::Vec3 ZeroOf(const io::PointCloud& cloud, double unit) {
    const auto& [low, high] = cloud.bounds;
    const kernel::Vec3 middle{0.5 * unit * (low.x + high.x), 0.5 * unit * (low.y + high.y), unit * low.z};
    return std::max({std::abs(middle.x), std::abs(middle.y), std::abs(middle.z)}) > kFarAway ? middle : kernel::Vec3{};
}

viewport::PointCloudGeometry GeometryOf(const PointCloudLink& link, const std::shared_ptr<const io::PointCloud>& cloud) {
    viewport::PointCloudGeometry out;
    out.points = {cloud, &cloud->points};
    out.colors = {cloud, &cloud->colors};
    out.scale = link.unit;
    out.pointSize = link.pointSize;
    out.place = link.place;
    const auto& from = cloud->origin;
    out.place.origin = document::PointIn(link.place, {from.x * link.unit - link.zero.x, from.y * link.unit - link.zero.y, from.z * link.unit - link.zero.z});
    return out;
}

} // namespace

std::shared_ptr<const io::PointCloud> PointCloudCommands::PointsOf(const std::string& file) {
    if (const auto known = loadedClouds_.find(file); known != loadedClouds_.end() && known->second) {
        return known->second;
    }
    QProgressDialog progress(tr("Reading the points…"), tr("Cancel"), 0, 1000, &workspace_);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(700);
    io::PointCloudOptions options;
    options.unit = 1.0; // The view scales them, so that another unit needs no other reading.
    auto read = io::ReadPointCloud(document::ComponentPath(file), options, [&progress](double share) {
        progress.setValue(static_cast<int>(1000.0 * share));
        return !progress.wasCanceled();
    });
    auto cloud = read ? std::make_shared<const io::PointCloud>(std::move(read.value)) : nullptr;
    loadedClouds_[file] = cloud;
    if (!read) {
        const QString name = QFileInfo(QString::fromStdString(file)).fileName();
        workspace_.Refuse(tr("The points of %1 are not shown. %2.").arg(name, QString::fromStdString(read.error)));
    }
    return cloud;
}

void PointCloudCommands::ShowPointClouds(const PointCloudLink* draft) {
    auto clouds = document::ReadPointClouds(workspace_.session_);
    if (draft) {
        std::erase_if(clouds, [&](const auto& cloud) { return cloud.id == draft->id; });
        clouds.push_back(*draft);
    }
    std::vector<viewport::PointCloudGeometry> shown;
    std::vector<std::string> missing;
    for (const auto& cloud : clouds) {
        if (!cloud.visible) {
            continue;
        }
        if (const auto points = loadedClouds_.find(cloud.file); points == loadedClouds_.end()) {
            missing.push_back(cloud.file);
        } else if (points->second) {
            shown.push_back(GeometryOf(cloud, points->second));
        }
    }
    if (workspace_.viewport_) {
        workspace_.viewport_->SetPointClouds(shown);
    }
    if (missing.empty() || std::exchange(readsClouds_, true)) {
        return;
    }
    // Not now: the document may still be opening.
    QMetaObject::invokeMethod(this, [this, missing]() {
        for (const auto& file : missing) {
            static_cast<void>(PointsOf(file));
        }
        readsClouds_ = false;
        ShowPointClouds();
    }, Qt::QueuedConnection);
}

void PointCloudCommands::OnAttachPointCloud() {
    QStringList endings;
    for (const auto& ending : io::PointCloudEndings()) {
        endings << QStringLiteral("*") + QString::fromStdString(ending);
    }
    const QString picked = files::OpenFileName(&workspace_, tr("Attach Point Cloud"), FolderWith(workspace_.documentPath_),
                                               tr("Point clouds (%1)").arg(endings.join(QLatin1Char(' '))));
    if (picked.isEmpty()) {
        return;
    }
    const auto linked = FileToLink(picked);
    if (!linked) {
        workspace_.Refuse(QString::fromStdString(linked.error));
        return;
    }
    const QString& file = linked.value;
    PointCloudLink link;
    link.file = document::ComponentFileName(ToPath(file));
    link.name = QFileInfo(file).completeBaseName().toStdString();
    for (const auto& cloud : document::ReadPointClouds(workspace_.session_)) {
        link.id = std::max(link.id, cloud.id);
    }
    ++link.id;
    loadedClouds_.erase(link.file); // It may have changed.
    if (const auto points = PointsOf(link.file)) {
        link.zero = ZeroOf(*points, link.unit);
        EditPointCloud(link, true);
    }
}

void PointCloudCommands::EditPointCloud(PointCloudLink link, bool isNew) {
    const auto points = PointsOf(link.file);
    if (!points) {
        return;
    }
    const PointCloudLink before = link;
    ParameterDialog panel(isNew ? tr("Attach Point Cloud") : tr("Point Cloud"), &workspace_);
    QStringList names;
    int current = 0;
    for (std::size_t i = 0; i < kUnits.size(); ++i) {
        names << QCoreApplication::translate("PointCloud", kUnits[i].name);
        current = std::abs(kUnits[i].millimeters - link.unit) < 1.0e-9 ? static_cast<int>(i) : current;
    }
    auto* units = panel.AddChoice(QStringLiteral("units"), tr("Units of the file:"), names);
    units->setCurrentIndex(current);
    const auto turned = document::AnglesOf(link.place);
    const auto& at = link.place.origin;
    const auto* x = panel.AddLength(QStringLiteral("x"), tr("X:"), at.x, -kReach, kReach);
    const auto* y = panel.AddLength(QStringLiteral("y"), tr("Y:"), at.y, -kReach, kReach);
    const auto* z = panel.AddLength(QStringLiteral("z"), tr("Z:"), at.z, -kReach, kReach);
    const auto* turnX = panel.AddAngle(QStringLiteral("turnX"), tr("Turn around X:"), turned.x, -360.0, 360.0);
    const auto* turnY = panel.AddAngle(QStringLiteral("turnY"), tr("Turn around Y:"), turned.y, -360.0, 360.0);
    const auto* turnZ = panel.AddAngle(QStringLiteral("turnZ"), tr("Turn around Z:"), turned.z, -360.0, 360.0);
    const auto* size = panel.AddNumber(QStringLiteral("pointSize"), tr("Size of the points:"), tr(" px"), link.pointSize, 1.0, 20.0, 0);
    auto* note = panel.AddNote(QStringLiteral("cloudNote"));
    const auto read = [&]() {
        const double unit = kUnits[static_cast<std::size_t>(std::max(0, units->currentIndex()))].millimeters;
        if (unit != link.unit) {
            link.unit = unit;
            link.zero = ZeroOf(*points, unit);
        }
        link.place = document::PlaceFromAngles({x->value(), y->value(), z->value()}, {turnX->value(), turnY->value(), turnZ->value()});
        link.pointSize = size->value();
    };
    const auto show = [&]() {
        read();
        const QLocale locale;
        const auto& [low, high] = points->bounds;
        const auto count = static_cast<qulonglong>(points->points.size());
        const QString all = points->pointsInFile > count
                                ? tr("Shows %1 of %2 points.").arg(locale.toString(count), locale.toString(static_cast<qulonglong>(points->pointsInFile)))
                                : tr("%1 points.").arg(locale.toString(count));
        const bool wasMoved = link.zero.x != 0.0 || link.zero.y != 0.0 || link.zero.z != 0.0;
        note->setText(all + QLatin1Char('\n') + viewport::SizeText({(high.x - low.x) * link.unit, (high.y - low.y) * link.unit, (high.z - low.z) * link.unit}, workspace_.Unit(), 0) +
                      (wasMoved ? QLatin1Char('\n') + tr("The file counts from far away, so its middle is put on the center point.") : QString()));
        ShowPointClouds(&link);
    };
    connect(&panel, &ParameterDialog::ValueChanged, &panel, show);
    show();
    const bool isEmpty = workspace_.session_.ListBodies().empty() && document::ReadPointClouds(workspace_.session_).empty();
    if (isNew && isEmpty && workspace_.viewport_) {
        workspace_.viewport_->FitAll();
    }
    if (!panel.Run()) {
        ShowPointClouds();
        return;
    }
    read();
    link.visible = true;
    ChangePointCloud(before.id, link, isNew ? tr("Attached %1.") : tr("Changed %1."));
}

#else

void PointCloudCommands::ShowPointClouds(const PointCloudLink*) {}
void PointCloudCommands::OnAttachPointCloud() {
    workspace_.Refuse(tr("This build cannot read point clouds."));
}
void PointCloudCommands::EditPointCloud(PointCloudLink, bool) {
    OnAttachPointCloud();
}

#endif

void PointCloudCommands::ChangePointCloud(int id, const std::optional<PointCloudLink>& to, const QString& done) {
    auto clouds = document::ReadPointClouds(workspace_.session_);
    const auto here = std::find_if(clouds.begin(), clouds.end(), [id](const auto& cloud) { return cloud.id == id; });
    const QString name = QString::fromStdString(to ? to->name : here == clouds.end() ? std::string() : here->name);
    if (to && here == clouds.end()) {
        clouds.push_back(*to);
    } else if (to) {
        *here = *to;
    } else if (here != clouds.end()) {
        clouds.erase(here);
    }
    if (!workspace_.Report(document::StorePointClouds(workspace_.session_, clouds), done.arg(name))) {
        ShowPointClouds();
    }
}

void PointCloudCommands::AddPointCloudRows(QTreeWidgetItem* root) {
    const auto clouds = document::ReadPointClouds(workspace_.session_);
    if (clouds.empty()) {
        return;
    }
    auto* group = new QTreeWidgetItem(root, {tr("Point Clouds (%1)").arg(clouds.size())});
    group->setIcon(0, MakeCadIcon(QStringLiteral("point-cloud"), 16));
    group->setData(0, kRoleGroup, QStringLiteral("pointClouds"));
    for (const auto& cloud : clouds) {
        auto* row = new QTreeWidgetItem(group, {QString::fromStdString(cloud.name)});
        row->setIcon(0, MakeCadIcon(QStringLiteral("point-cloud"), 16));
        row->setData(0, kRoleCloud, cloud.id);
        row->setToolTip(0, tr("%1\nDouble-click to change its place").arg(QString::fromStdString(cloud.file)));
        if (!cloud.visible) {
            row->setForeground(0, CurrentTheme().faintText);
        } else if (const auto points = loadedClouds_.find(cloud.file); points != loadedClouds_.end() && !points->second) {
            row->setForeground(0, CurrentTheme().error);
            row->setToolTip(0, tr("The points of %1 cannot be read").arg(QString::fromStdString(cloud.file)));
        }
    }
}

std::optional<PointCloudLink> PointCloudCommands::PointCloudOf(const QTreeWidgetItem* item) const {
    const int id = item ? item->data(0, kRoleCloud).toInt() : 0;
    for (const auto& cloud : document::ReadPointClouds(workspace_.session_)) {
        if (cloud.id == id) {
            return cloud;
        }
    }
    return std::nullopt;
}

bool PointCloudCommands::AddPointCloudActions(QMenu& menu, const QTreeWidgetItem* item) {
    const auto cloud = PointCloudOf(item);
    if (!cloud) {
        return false;
    }
    const auto run = [this](auto command) { return [this, command]() { ParameterDialog::RunCommand(&workspace_, command); }; };
    menu.addAction(tr("Edit Point Cloud"), this, run([this, link = *cloud]() { EditPointCloud(link, false); }));
    auto* visible = menu.addAction(tr("Visibility"), this, run([this, link = *cloud]() mutable {
        link.visible = !link.visible;
        ChangePointCloud(link.id, link, link.visible ? tr("%1 is shown.") : tr("%1 is hidden."));
    }));
    visible->setCheckable(true);
    visible->setChecked(cloud->visible);
    menu.addAction(tr("Delete"), this, run([this, id = cloud->id]() { ChangePointCloud(id, std::nullopt, tr("Removed %1. Its file stays.")); }));
    menu.addSeparator();
    return true;
}

} // namespace spark3d::ui::desktop
