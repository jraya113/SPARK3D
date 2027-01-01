#pragma once

namespace spark3d::kernel {

/// Ends main(): `return EndProgram(code);`, after everything else there is gone. Gives `code` back. A step of the library
/// that took too long may still run, and would use what the end of a program takes apart. The program then ends here at
/// once, with the same code. One that forgets this reports a failure in that case, so that it hides none.
[[nodiscard]] int EndProgram(int code);

} // namespace spark3d::kernel
