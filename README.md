# Legion Console

Legion Console is a Linux desktop utility in development for Lenovo Legion and LOQ laptops. The current build reads CPU utilization, CPU temperature on supported CPU drivers, battery charge, and up to three fans exposed by the LenovoLegionLinux hwmon driver. The dashboard also shows the active Linux power profile and battery conservation status when available. The overview adds live logical CPU, RAM, fan, and GPU meters, plus clock, swap, and VRAM bars. GPU meters use the detected DRM device and display readings only when its driver exposes them and reports the device active. For already-active NVIDIA devices, `nvidia-smi` supplies the device name, usage, graphics clock, VRAM, temperature, and power. The probe is skipped when an NVIDIA GPU is suspended or its runtime state cannot be verified.

The Battery tab shows external power, charging state, power draw, temperature, battery health, energy, and cycle count when the hardware reports them. History and CSV export include charge, power, and temperature, with selectable ranges from 15 minutes to 24 hours.

The Power page lists the kernel platform profiles and CPU frequency policies, including governor, energy preference, boost, and available clock bounds.

The Fans page loads the active curve in the background. It plots RPM when the driver encoding or firmware calibration is known and shows the selected point’s rise and fall thresholds. The overview can use the active curve ceiling when the driver only exposes a conversion reference.

The left sidebar includes Graphics, Display, Audio, Lighting, and Network. Audio controls default output and microphone level and mute through WirePlumber (`wpctl`). Display lists modes through KDE's `kscreen-doctor` when installed and can change brightness through PowerDevil. Lighting presents keyboard backlight modes when UPower exposes them. Network reads connection status and controls the Wi-Fi radio through NetworkManager. These integrations are optional and the simulator keeps changes in memory.

## Build and run

Install a C++20 compiler, CMake, Ninja, and Qt 6 Widgets development files. On Fedora the corresponding packages are `gcc-c++`, `cmake`, `ninja-build`, and `qt6-qtbase-devel`.

```sh
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
./build/legion-console
```

Use `--simulate normal` to launch with fixture data. Use `--simulate limited` to exercise a missing battery reading and unsupported discrete GPU telemetry. Use `--simulate timeout` to see stale readings or `--simulate no-igpu` to test a discrete-only system. The simulator requires no Lenovo driver or elevated privileges.

To build and test the telemetry domain without Qt, configure a separate build with `-DLEGION_BUILD_GUI=OFF`.

## Verification

CTest exercises telemetry status handling and launches the Qt dashboard offscreen with the limited scenario. For desktop verification, launch on Wayland and X11 at integer and fractional scale, then resize, maximize, restore, close, and relaunch. Check that the readings remain legible and continue updating.

## Fedora RPM

Build the package with `rpm-build` installed.

```sh
cpack --config build/CPackConfig.cmake -G RPM -B build/packages
sudo dnf install ./build/packages/legion-console-*.rpm
```

Open **Legion Console** from the application menu. The package installs the app, launcher, icon, and D-Bus-activated hardware service with its Polkit action. LenovoLegionLinux is managed independently. The RPM is built for the Fedora release and architecture of the build host.

## Physical read-only smoke test

1. On the test laptop, confirm the model, BIOS, kernel module, and CLI detection on the Diagnostics tab. Copy the report and check that it excludes serial numbers and the home directory path.
2. Launch with no flags. Confirm that CPU usage begins updating after the second poll. Check battery charge, CPU temperature, and fan speed against the corresponding Linux readings.
3. Leave the app open for at least 20 seconds. Open History, select a metric, and export CSV. Check timestamps, units, and unavailable readings. Close and reopen the live app and verify that its recent history is retained.
4. Repeat the window checks from the Verification section on both display backends. Run a simulator scenario and confirm the dashboard labels its data as simulated.


## Battery conservation smoke test

The write control is gated to model 83JC with BIOS PQCN26WW and the expected LenovoLegionLinux interfaces. The Overview displays the confirmed conservation state. Enabling conservation requires rapid charging to be off.

1. With the RPM installed, open Legion Console in an active desktop session. Record model, BIOS, and current conservation state. Verify that rapid charging is disabled before a test that will enable conservation or restore an enabled setting.
2. In Overview, use the conservation button and cancel the Polkit prompt once. Confirm that the original reading remains.
3. Use the button again, approve the prompt, and compare the refreshed reading with `legion_cli batteryconservation-status`.
4. Restore the original setting through the same button and verify it again. Record both changes and the restoration result.
