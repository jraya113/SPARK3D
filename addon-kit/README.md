# Add-on kit

Everything that is needed to write an add-on for SPARK3D that is a program of its own.

- `include/spark3d/addon/addon.h` is the whole interface, in plain C. SPARK3D and add-ons share it, so members of its structs are only added at the end.
- `include/spark3d/addon/addon.hpp` makes it a C++ class. It needs nothing but the standard library.
- `samples/body-table` lists the bodies in a panel, saves them as a table and adds a block. Its `CMakeLists.txt` says how to build it and use it.

The manual has the functions that an add-on can call, under "Addons tab". Small add-ons need none of this: scripts in JavaScript are enough for commands that only build features.

An add-on runs inside SPARK3D and with all rights of the person who uses it. A crash in it ends SPARK3D. SPARK3D is under the GNU General Public License, version 3. Find out what that means for the license of your add-on before you give it to others.
