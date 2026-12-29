# tests

GoogleTest regression suite covering headless `/core` geometry, sketch constraints, document transactions, I/O round-trips, meshing bridges, and out-of-process solver runners.

- **Boundary**: Headless tests must compile and run without Qt or a display server.
- **Policy**: Keep test fixtures lightweight; never commit large upstream binaries or solver build outputs.

## Simulation benchmarks

`spark3d_simulation_benchmarks` solves studies whose exact answers are known, from the CAD body to the result: bending under a load and under its own weight, the stress at a hole, three natural frequencies, heat, thermal stress, and a study that follows its part when the part gets longer. It prints how far off each result is. It needs CalculiX and fails without it, so that a missing solver never looks like a passed test.

```bash
python3 scripts/run_simulation_benchmarks.py
```

It runs with the other tests too. `ctest -L benchmark` runs it alone. It runs on the project's own computers, never on GitHub's.

## Memory checks

The preset `linux-clang-asan` builds the program and its tests with AddressSanitizer and UndefinedBehaviorSanitizer. A test stops as soon as the code uses memory that is not its own, or does something that C++ does not define. The checks make programs two to three times slower and are never part of a release. They need Clang on Linux with its `compiler-rt` package.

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
