#pragma once

namespace spark3d::ui::shell {

/// Takes the back button from SparkActivity (android/src). Call it on Qt's main thread once the application object exists.
void ListenToBackButton();

/// Shows the app that was in front before. This one goes on.
void PutIntoBackground();

} // namespace spark3d::ui::shell
