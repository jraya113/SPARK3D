#pragma once

// What the files of the Render page share.

#include "render_page.hpp"

#include <QImage>
#include <QString>
#include <QTreeWidgetItem>

#include <algorithm>
#include <array>
#include <map>
#include <string>
#include <vector>

namespace spark3d::ui::desktop::detail {

inline constexpr int kThumbnail = 44;
inline constexpr int kPanelWidth = 290;
inline constexpr const char* kLampDrag = "lampDrag";
inline constexpr int kIdRole = Qt::UserRole;
inline constexpr int kBodyRole = Qt::UserRole; // Of a row in the list of parts. Empty for all parts
inline constexpr int kPartRole = Qt::UserRole + 1;

struct PictureSize {
    const char* name;
    int width;
    int height;
};

inline constexpr std::array<PictureSize, 7> kSizes{{{QT_TRANSLATE_NOOP("spark3d::ui::desktop::RenderPage", "Full HD (1920 × 1080)"), 1920, 1080},
                                             {QT_TRANSLATE_NOOP("spark3d::ui::desktop::RenderPage", "4K (3840 × 2160)"), 3840, 2160},
                                             {QT_TRANSLATE_NOOP("spark3d::ui::desktop::RenderPage", "Photo 3:2 (2400 × 1600)"), 2400, 1600},
                                             {QT_TRANSLATE_NOOP("spark3d::ui::desktop::RenderPage", "Square (1600 × 1600)"), 1600, 1600},
                                             {QT_TRANSLATE_NOOP("spark3d::ui::desktop::RenderPage", "Upright (1080 × 1920)"), 1080, 1920},
                                             {QT_TRANSLATE_NOOP("spark3d::ui::desktop::RenderPage", "A4 across, 300 dpi (3508 × 2480)"), 3508, 2480},
                                             {QT_TRANSLATE_NOOP("spark3d::ui::desktop::RenderPage", "A4 upright, 300 dpi (2480 × 3508)"), 2480, 3508}}};

[[nodiscard]] inline QImage ToImage(const render::Picture& picture, bool transparent) {
    if (picture.rgba.empty()) {
        return {};
    }
    const QImage view(picture.rgba.data(), picture.width, picture.height, 4 * picture.width, QImage::Format_RGBA8888);
    return view.convertToFormat(transparent ? QImage::Format_ARGB32 : QImage::Format_RGB32);
}

[[nodiscard]] inline int IndexOf(const std::vector<std::string>& ids, const std::string& id) {
    const auto found = std::find(ids.begin(), ids.end(), id);
    return found == ids.end() ? -1 : static_cast<int>(found - ids.begin());
}

[[nodiscard]] inline RenderTarget TargetOf(const QTreeWidgetItem& item) {
    return {item.data(0, kBodyRole).toString().toStdString(), item.data(0, kPartRole).toString().toStdString()};
}

/// Pictures of balls made of each material. They are the same in every document.
[[nodiscard]] inline std::map<QString, QImage>& Thumbnails() {
    static std::map<QString, QImage> pictures;
    return pictures;
}

} // namespace spark3d::ui::desktop::detail

namespace spark3d::ui::desktop {

template <typename Edit>
void RenderPage::Set(const QString& kind, const Edit& edit) {
    if (filling_) {
        return;
    }
    RenderSettings changed = settings_;
    edit(changed);
    Change(changed, kind);
}

template <typename Edit>
void RenderPage::SetLamp(const QString& kind, const Edit& edit) {
    if (lamp_ >= 0) {
        Set(kind, [&](RenderSettings& s) { edit(s.lamps[static_cast<std::size_t>(lamp_)]); });
    }
}

} // namespace spark3d::ui::desktop
