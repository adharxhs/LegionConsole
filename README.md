# Legion Console

Legion Console is a Linux system monitor and hardware control utility for Lenovo Legion and LOQ laptops. Standard system monitoring works without LenovoLegionLinux. Hardware controls depend on the model, BIOS, driver, and desktop session. The primary test system is a Lenovo LOQ 15ARP9 (83JC) with BIOS PQCN26WW running Fedora KDE.

## What it does

- **Monitor the system.** See live CPU, memory, swap, GPU, network, and drive activity. Inspect logical CPU histories, search and sort processes, and end a selected process using your Linux account's permissions.
- **Control supported hardware.** Switch power profiles, manage battery conservation, and edit the shared Custom fan curve on supported hardware. Display brightness, keyboard backlight, audio, and Wi-Fi use the available desktop services.
- **Review recent activity.** Collect telemetry in the background and inspect or export up to 24 hours of recordings. Check a selected drive's SMART health on demand.

## Get started

Open **Legion Console** from the application menu after installing the Fedora RPM. The installed launcher starts background collection at desktop login. Open the window to view recent readings or press **Ctrl+Q** to stop collection for the session.

To build and try simulated data on Fedora:

```sh
sudo dnf install gcc-c++ cmake ninja-build qt6-qtbase-devel qt6-qtsvg
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
sim_data="$(mktemp -d)"
XDG_DATA_HOME="$sim_data" ./build/legion-console --simulate normal
```

## Documentation

- [Installation and builds](docs/installation.md) covers Fedora RPMs, simulator modes, and builds without Qt.
- [User guide](docs/user-guide.md) explains each tab, background collection, and history.
- [Hardware compatibility](docs/compatibility.md) describes driver, desktop, and permission requirements.
- [Troubleshooting](docs/troubleshooting.md) covers missing readings, fan readback, and launcher issues.
- [Architecture](docs/architecture.md) traces sampling, history, and hardware control requests.
- [Contributing](CONTRIBUTING.md) describes change and review expectations.
- [Verification](docs/verification.md) contains test commands and hardware smoke checks.
- [Changelog](CHANGELOG.md) summarizes updates in the Fedora RPM builds.
