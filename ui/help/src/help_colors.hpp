#pragma once

#include "spark3d/ui/icons/icon_library.hpp"

#include <QPalette>
#include <QTextDocument>
#include <QTextFrame>
#include <QTextTable>

namespace spark3d::ui::help {

/// The colors of the manual and the About window.
inline QPalette WindowColors(icons::IconTheme theme) {
    const bool blueprint = theme == icons::IconTheme::DesktopBlueprint;
    const bool dark = blueprint || theme == icons::IconTheme::DesktopDark;
    const QColor window = blueprint ? QColor(0x12, 0x32, 0x62) : dark ? QColor(0x3b, 0x44, 0x53)
                                                                      : QColor(0xf5, 0xf5, 0xf5);
    const QColor page = blueprint ? QColor(0x0c, 0x26, 0x4e) : dark ? QColor(0x2e, 0x36, 0x42)
                                                                    : QColor(0xff, 0xff, 0xff);
    const QColor text = dark ? QColor(0xf0, 0xf2, 0xf5) : QColor(0x2b, 0x2f, 0x36);
    const QColor accent = blueprint ? QColor(0x7c, 0xc0, 0xf5) : dark ? QColor(0x6c, 0xb2, 0xff)
                                                                      : QColor(0x06, 0x74, 0xb8);
    QPalette palette;
    palette.setColor(QPalette::Window, window);
    palette.setColor(QPalette::Button, window);
    palette.setColor(QPalette::Base, page);
    palette.setColor(QPalette::AlternateBase, window);
    for (const auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText}) {
        palette.setColor(role, text);
    }
    palette.setColor(QPalette::PlaceholderText, blueprint ? QColor(0xa9, 0xc3, 0xe6) : dark ? QColor(0xa9, 0xb2, 0xbe)
                                                                                            : QColor(0x6b, 0x72, 0x7c));
    palette.setColor(QPalette::Link, accent);
    palette.setColor(QPalette::Highlight, accent);
    palette.setColor(QPalette::HighlightedText, dark ? QColor(0x10, 0x1a, 0x24) : QColor(0xff, 0xff, 0xff));
    return palette;
}

/// Markdown tables have no lines of their own.
inline void DrawTableLines(const QTextDocument* document, const QColor& line) {
    for (auto* frame : document->rootFrame()->childFrames()) {
        if (auto* table = qobject_cast<QTextTable*>(frame)) {
            auto format = table->format();
            format.setBorder(1);
            format.setBorderBrush(line);
            format.setBorderStyle(QTextFrameFormat::BorderStyle_Solid);
            format.setBorderCollapse(true);
            format.setCellPadding(6);
            format.setCellSpacing(0);
            table->setFormat(format);
        }
    }
}

} // namespace spark3d::ui::help
