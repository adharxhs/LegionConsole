# Legion Console

Legion Console is a Linux desktop utility in development for Lenovo Legion and LOQ laptops. The current build reads CPU utilization, CPU temperature on supported CPU drivers, battery charge, and the first fan exposed by the LenovoLegionLinux hwmon driver. Live GPU utilization is pending.

## Build and run

Install a C++20 compiler, CMake, Ninja, and Qt 6 Widgets development files. On Fedora the corresponding packages are `gcc-c++`, `cmake`, `ninja-build`, and `qt6-qtbase-devel`.

```sh
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
./build/legion-console
```

Use `--simulate normal` to launch with fixture data. Use `--simulate limited` to exercise a missing battery reading and unsupported discrete GPU telemetry. Use `--simulate timeout` to see stale readings. The simulator requires no Lenovo driver or elevated privileges.

To build and test the telemetry domain without Qt, configure a separate build with `-DLEGION_BUILD_GUI=OFF`.

## Verification

CTest exercises telemetry status handling and launches the Qt dashboard offscreen with the limited scenario. For desktop verification, launch on Wayland and X11 at integer and fractional scale, then resize, maximize, restore, close, and relaunch. Check that the readings remain legible and continue updating.
