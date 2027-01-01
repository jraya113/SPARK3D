# tests

GoogleTest regression suite covering headless `/core` geometry, sketch constraints, document transactions, I/O round-trips, meshing bridges, and out-of-process solver runners.

- **Boundary**: Headless tests must compile and run without Qt or a display server.
- **Policy**: Keep test fixtures lightweight; never commit large upstream binaries or solver build outputs.

## Memory checks

The preset `linux-clang-asan` builds the program and its tests with AddressSanitizer and UndefinedBehaviorSanitizer. A test stops as soon as the code uses memory that is not its own, or does something that C++ does not define. The checks make programs two to three times slower and are never part of a release. They need Clang on Linux with its `compiler-rt` package. `cmake/memory_checks_ignore.txt` names what they leave out and why.

```bash
cmake --preset linux-clang-asan
cmake --build --preset linux-clang-asan
ctest --preset linux-clang-asan
```

The test preset sets `ASAN_OPTIONS=detect_leaks=0:allocator_may_return_null=1`. Open CASCADE and Qt keep some memory until the program ends, and Open CASCADE itself turns a refused request for too much memory into an error. Set it too when you start a test program by hand. The preset leaves out one desktop test, `DesktopCoolingTest.AFanCoolsAPartAndTheAirIsShown`, whose air solver takes longer under the checks than the test waits. The tests of that solver itself run.

## Damaged files

- `spark3d_damaged_files_tests` runs in every build. It gives each reader in `damaged_files/file_readers.cpp` good files and then damaged ones. A reader may refuse a file, but it must not crash and must not throw. The damage is the same on every run.
- `scripts/search_damaged_files.py` searches for new damaged files with libFuzzer, in a build with the preset `linux-clang-asan`. It says which files stopped a reader and how to repeat them. Turn each one into a small test before you correct the fault.

```bash
python3 scripts/search_damaged_files.py build/linux-clang-asan --seconds 60
```

- **New file reader**: add it to `file_readers.cpp` with a sample that the code makes itself.
- **Whole numbers from JSON**: use `package::WholeNumber` and not `get<int>()`, which does not check the range.
- **BREP text**: `ReadCheckedBrep` reads it, because `BRepTools::Read` does not check the numbers that name other parts of the file. Use `KernelAdapter::DeserializeBrep` for every BREP text that comes from a file.
- **Not solved**: some damaged IGES files make Open CASCADE repair a shape without an end. Nothing in the program can stop that, so the ordinary test reads only good IGES files. The search can stop there with a timeout. A BREP file can do the same while Open CASCADE checks its round edges, but only about one damaged file in 300,000 did.

## Reference results

`spark3d_reference_tests` calculates studies, flights, rockets, flat patterns, drawings, and the calculators again and compares them with the values in `reference_results/values`. It shows that a result has changed, not that it is right: other tests compare with textbooks and measurements. Each test says how far a value may be off on another computer.

- **For a refactoring**: save the results of the code before your change in a folder of your own, and compare the code after it with them. On the same computer with the same build settings, every value must be the same to the last digit.

```bash
SPARK3D_REFERENCE_RESULTS=write SPARK3D_REFERENCE_FOLDER=/tmp/before tests/spark3d_reference_tests
SPARK3D_REFERENCE_RESULTS=exact SPARK3D_REFERENCE_FOLDER=/tmp/before tests/spark3d_reference_tests
```

- **When a result has to change**: that is never part of a refactoring. Say in the commit what changed and why the new value is right, and save the values again with `SPARK3D_REFERENCE_RESULTS=write` alone. Run the program itself for it and not `ctest`.
- **New calculation**: add a test with a few values that depend on all of it.

## Files of earlier versions

`old_files_tests.cpp` opens the files in `data/old_files`, which earlier versions of Spark Designer wrote, changes the part, and saves it again. Never write these files anew with today's program. When the format gets a new version, add a file that the last program before it wrote.

## QML files

`scripts/check_qml.py` checks the QML files with Qt's own program `qmllint` and finds misspelled names before a tablet shows them. `qml_check_tests.py` tests the script.

```bash
python3 scripts/check_qml.py --qt build/linux-gcc-release/vcpkg_installed/x64-linux
```
