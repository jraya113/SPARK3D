#pragma once

#include <functional>

namespace spark3d::kernel {

/// Runs `work`, which calls Open CASCADE. When the library uses a null pointer or an impossible address in there, `work`
/// ends with a Standard_Failure like after any other error of the library, and not the whole program.
///
/// Rounding edges needs this: for some corners, Open CASCADE 8.0 uses an edge or a surface that it did not find.
/// Those corners cannot be told apart beforehand. Thick walls need it too: where two of them meet in a piece without an
/// edge, the library looks that edge up under the number -1. Only faults at addresses that never hold memory count,
/// because such an access has changed nothing. Any other fault ends the program as before, and so does one outside of
/// `work` or on another thread. Treat what `work` was making as unfinished afterwards.
void GuardLibrary(const std::function<void()>& work);

} // namespace spark3d::kernel
