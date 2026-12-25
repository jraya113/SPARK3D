#pragma once

#include <QString>
#include <QUrl>

#include <optional>

namespace spark3d::ui::help {

/// A video that is too large to be built in. The manual knows it only by its number, such as SPK-D-018,
/// so the file can move to YouTube without a change to the text: manual/videos.csv holds the address.
struct RecordedVideo {
    QString number;
    QString title;
    QUrl address; // Empty until the video is online
};

/// Reads one from the list, or nothing if the number is not in it.
[[nodiscard]] std::optional<RecordedVideo> FindRecordedVideo(const QString& number);

/// The file of a video in `folder` or a folder in it: the page that plays it in steps, or else the video itself.
[[nodiscard]] QString FindVideoFile(const QString& folder, const QString& number);

} // namespace spark3d::ui::help