# Installation and builds

## Fedora RPM

Install the RPM built for your Fedora release and architecture using DNF. For Legion Console 0.2.0 on Fedora 45 x86-64, run these commands from the directory containing the RPM.

```sh
sudo dnf install ./legion-console-0.2.0.rpm
rpm -q legion-console
```

Open **Legion Console** from the application menu as your normal desktop user. The RPM installs the application, desktop launcher, icons, login autostart entry, and the D-Bus hardware helper with its systemd and Polkit configuration. D-Bus starts the helper when it is needed. Install and maintain LenovoLegionLinux separately for supported laptop controls. See [hardware compatibility](compatibility.md).

Before reopening an upgraded version, press **Ctrl+Q** in the existing window to exit its background process. The launcher opens an active instance if one already exists. Check [launcher troubleshooting](troubleshooting.md#the-launcher-opens-an-older-version) if the window still looks like the previous version.

## Build from source

From the repository root on Fedora:

```sh
sudo dnf install gcc-c++ cmake ninja-build qt6-qtbase-devel qt6-qtsvg
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
```

The desktop build needs the Qt 6 Widgets, Concurrent, SQL, D-Bus, and Network development components. Tests also require Qt Test. The app uses the Qt SQLite driver for history and Qt SVG support for its icons. A configured Qt SDK can be selected with `-DQt6_DIR=/path/to/lib/cmake/Qt6`.

Build the Fedora package after compiling:

```sh
sudo dnf install rpm-build
cpack --config build/CPackConfig.cmake -G RPM -B build/packages
```

CPack prints the full RPM path. Use that specific file in the install command. The desktop executable in the build directory can monitor your system directly. For privileged controls, use a matching RPM so the desktop and hardware helper are installed together.

## Run the simulator

The simulator exercises the GUI with fixture data and simulated controls. Give it a temporary data directory so it can run alongside a normal instance without sharing the launcher lock or settings.

```sh
sim_data="$(mktemp -d)"
XDG_DATA_HOME="$sim_data" ./build/legion-console --simulate normal
```

Pass one of these values to `--simulate`:

- `normal` provides typical readings and supported controls.
- `limited` exercises missing readings and unavailable discrete GPU telemetry.
- `timeout` exercises stale or unavailable readings.
- `no-igpu` exercises the discrete-only GPU layout.

For a quick GUI startup smoke check, add `--exit-after-ms 1500`. Simulator history is held in memory for the session.

## Build the monitoring backend without Qt

```sh
cmake -S . -B build-headless -G Ninja -DLEGION_BUILD_GUI=OFF
cmake --build build-headless
ctest --test-dir build-headless --output-on-failure
```

This configuration builds the Linux telemetry library and its domain tests. Use the desktop configuration for the application and RPM.
