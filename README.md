# Legion Console

Legion Console is a Linux system monitor and hardware control utility for Lenovo Legion and LOQ laptops. The primary test system is a Lenovo LOQ 15ARP9 (83JC) with BIOS PQCN26WW running Fedora KDE.

## What it does

- **Monitor the system.** See live CPU, memory, swap, GPU, network, and drive activity. Inspect logical CPU histories, search and sort processes, and end a selected process using your Linux account's permissions.
- **Control supported hardware.** Switch power profiles, manage battery conservation, and edit the shared Custom fan curve on supported hardware. Display brightness, keyboard backlight, audio, and Wi-Fi use the available desktop services.
- **Review recent activity.** Collect telemetry in the background and inspect or export up to 24 hours of recordings. Check a selected drive's SMART health on demand.

## Release 0.2.0

The Fedora 45 x86-64 release file is `legion-console-0.2.0.rpm`. See the [installation guide](docs/installation.md#fedora-rpm) and [changelog](CHANGELOG.md#020).

After installing the RPM, open **Legion Console** from the application menu. Background collection starts at desktop login. Press **Ctrl+Q** to stop collection for the session.

## LenovoLegionLinux

Standard system monitoring works without LenovoLegionLinux. Install the driver separately to use supported Lenovo controls such as battery conservation, power profiles, and Custom fan curves. Available controls depend on the laptop model, BIOS, and driver. [Upstream LenovoLegionLinux project](https://github.com/johnfanv2/LenovoLegionLinux) · [Legion Console hardware compatibility](docs/compatibility.md#lenovo-hardware-controls)

## Build and try the simulator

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

## Disclaimer and licensing

Legion Console is developed independently of Lenovo. The Lenovo and Legion names identify the hardware this utility is designed to support.

To the extent permitted by applicable law, Legion Console is provided as is, without warranty. Fan curve and power profile changes affect cooling and power behavior. Check the requirements for your laptop and BIOS before applying changes. [Hardware compatibility](docs/compatibility.md#lenovo-hardware-controls)

This repository currently has no project-wide license file. The separately distributed LenovoLegionLinux driver has its own license. [LenovoLegionLinux license](https://github.com/johnfanv2/LenovoLegionLinux/blob/main/LICENSE)
