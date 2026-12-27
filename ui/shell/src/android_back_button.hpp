#pragma once

namespace spark3d::ui::shell {

/// Takes the back button from SparkActivity (android/src). Call it on Qt's main thread once the application object exists.
void ListenToBackButton();

} // namespace spark3d::ui::shell
