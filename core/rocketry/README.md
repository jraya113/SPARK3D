# core/rocketry

Calculations for model and high-power rockets that fly on commercial motors: weight and balance, center of pressure, drag, motor files (`.eng` and `.rse`) and a quick estimate of the height reached.

- **Boundary**: Headless C++20; zero Qt headers and no third-party dependencies. SI units.
- **Method**: Barrowman with OpenRocket's extensions, rewritten from OpenRocket 24.12 (GPL-3.0-or-later). `tests/rocketry_tests.cpp` compares eight rockets with it.
- **Limits**: One stage, one motor. No wind, tilt or parachute in the height estimate. Results near and above the speed of sound are less certain.
