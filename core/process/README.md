# core/process

Shared helper for starting out-of-process tools (CalculiX, OpenFOAM, ffmpeg, dwg2dxf, cadmpeg) and for passing file names to them.

- **Boundary**: Headless C++20; zero Qt headers and no third-party dependencies.
- **Encoding**: Arguments are UTF-8. Convert paths with `PathToUtf8`, never with `path.string()`, which uses the ANSI code page on Windows.
