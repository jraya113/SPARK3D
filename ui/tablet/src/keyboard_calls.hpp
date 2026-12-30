#pragma once

namespace spark3d::ui::tablet {

/// Answers what Android's keyboard has already asked, so that Qt's lock is free when this returns.
///
/// The keyboard asks from another thread. It takes the lock and holds it until the main thread has answered from its
/// event loop. While the main thread is busy, for example with writing a file, such a question can wait for long. When
/// the main thread then makes the surface of a window, Qt finds the lock taken and ends the program.
///
/// Call it when the keyboard has no focus object, or new questions can follow at once. Does nothing on other systems.
void AnswerKeyboard();

} // namespace spark3d::ui::tablet
