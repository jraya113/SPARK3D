#pragma once

class QCoreApplication;

namespace spark3d::ui::help {

/// Qt shows a text as a web page when it finds a tag in it, and then opens the pictures that it names,
/// also on another computer. Such a text can be a name in a file from someone else. After this, every
/// label of the app shows its text as it is written, also in message boxes and tool tips. A label for
/// a text with tags must say so with setTextFormat(Qt::RichText).
void KeepLabelsPlain(QCoreApplication& app);

} // namespace spark3d::ui::help
