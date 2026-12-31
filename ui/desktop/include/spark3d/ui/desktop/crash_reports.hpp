#pragma once

#include <QString>

class QWidget;

namespace spark3d::ui::desktop {

/// Where the reports are, on this computer only.
[[nodiscard]] QString CrashReportFolder();

/// From here on, a crash of this program writes a report below `folder`. Nothing ever sends it: SPARK3D
/// has no address to send it to. Returns false when this build or this system cannot write reports.
bool StartCrashReports(const QString& folder);

/// Before the program ends as it should.
void StopCrashReports();

/// Deletes all but the newest reports below `folder`.
void TrimCrashReports(const QString& folder, int kept);

/// Says what a report holds, and opens the folder.
void ShowCrashReports(QWidget* parent);

} // namespace spark3d::ui::desktop
