#pragma once

// TEMPORARY, for the branch claude/android-start-diagnosis only. Shows in the Android log what the
// app does while it starts, and what its threads wait for when the window stays empty.

namespace spark3d::ui::shell::diagnosis {

/// Call first in main(). Starts the thread that watches the start.
void Begin();
/// Writes a step of the start to the log.
void Step(const char* name);
/// Call once the application object exists. Counts the turns of the event loop.
void WatchEventLoop();
/// Takes most of the processor away from the main thread for a short time, when the system
/// property debug.spark3d.starve is 1. Call just before the window shows.
void StarveMainThread();

/// True when the system property debug.spark3d.guard is 1.
bool GuardWanted();

} // namespace spark3d::ui::shell::diagnosis
