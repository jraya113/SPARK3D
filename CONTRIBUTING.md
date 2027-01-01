# Working on Spark Designer

This page says how to start. [CLAUDE.md](CLAUDE.md) has the rules, for people and for AI programs alike, and the place of every part of the program.

## Build

You need CMake, Ninja, a C++20 compiler, and [vcpkg](https://vcpkg.io) with its folder in `VCPKG_ROOT`. The first build also builds Open CASCADE, VTK, and Qt, which takes hours. Later ones take minutes.

```bash
git clone --recurse-submodules <address of this repository>
cmake --list-presets
cmake --preset linux-gcc-release
cmake --build --preset linux-gcc-release
```

On Windows the preset is `windows-msvc-release`. `scripts/setup_tools.sh` (Linux) and `scripts/setup_tools.ps1` (Windows) download the programs that Spark Designer starts, such as CalculiX and OpenFOAM. Without them the program builds too, and the tests that need them are skipped.

## Test

```bash
ctest --preset linux-gcc-release
```

[tests/README.md](tests/README.md) describes the kinds of tests. Three of them protect what people already have:

- **Reference results**: a calculation still gives the same numbers.
- **Files of earlier versions**: an old file opens, can be changed, and is saved as the same part.
- **Damaged files**: a broken file may be refused, but never stops the program.

## Before you hand in a change

1. Every new feature and every correction has a test.
2. Format only your own lines with `git clang-format`, and run `clang-tidy -p <build folder>` on the files you changed.
3. These find nothing:

```bash
python3 scripts/check_boundaries.py
python3 scripts/check_personal_info.py source
python3 scripts/check_qml.py --qt <folder of Qt>
```

4. A refactoring changes no behavior and no result. Something that looks wrong on the way is reported, and corrected in a change of its own.
5. No names, e-mail addresses, or folders of your computer in the code, the texts of commits, or pictures.

Builds and tests run on your own computer. Don't start the workflows on GitHub.

## License

Spark Designer is under the [GNU General Public License, version 3](LICENSE), and what you hand in is too. `addon-kit` is under the MIT license.
