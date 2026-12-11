# Legion Console

Legion Console is a Linux Task Manager and control console for Lenovo Legion and LOQ laptops. Standard CPU, memory, process, network, and storage monitoring uses Linux interfaces and works without LenovoLegionLinux. Optional laptop controls and sensors are available when the app detects the corresponding driver and capabilities.

- **Overview** shows live utilization meters, temperatures, fan speeds, and battery status. **CPU** and **Memory** provide live CPU and RAM graphs, expandable logical CPU histories, RAM cache, and separate swap history.
- **GPU** shows each detected adapter and its driver readings. The NVIDIA query runs only when the app can verify that all detected NVIDIA adapters are already active.
- **Processes** supports flat and tree views, search, sorting, and recent CPU and resident-memory history. Process CPU uses 100% for one fully loaded logical CPU. Disk and GPU readings depend on driver support and Linux permissions. End and Force stop use the selected process identity and Linux PID descriptors under the signed-in user's permissions.
- **Network** shows measured throughput separately from link speed. NetworkManager can supply Wi-Fi signal and connection details and continues to manage the Wi-Fi radio control.
- **Storage** separates physical drive activity from space on local mounted volumes. The aggregate counts physical drives once, including I/O on their partitions. Select a drive and click **Check Health** to see the SMART data Linux exposes through UDisks2. The check runs only on request.
- **Battery & Power**, **Display & Lighting**, and **Audio** keep the existing capability checks and controls. Battery temperature appears when Linux exposes the battery sensor.
- **Fans** shows the active fan curve. On the LOQ 83JC with BIOS PQCN26WW and compatible LenovoLegionLinux interfaces, Custom mode on AC uses one shared curve. You can adjust the first temperature threshold (45°C for a new draft where the firmware table permits it) and the RPM targets below the hottest step. **Save curve** applies the changes, checks hardware readback, and remembers the curve for future entries into Custom mode. The hottest RPM target is fixed. After a partial write, the editor compares the request with hardware readback. It offers to restore previous RPM targets when both fans originally shared the same targets and the firmware temperature steps are unchanged.
- **History** keeps up to 24 hours of system readings. Use the metric selector to inspect recorded CPU, memory, GPU, fan, network, and drive readings, or export the selected time range as CSV. Monitoring graphs restore up to five minutes on launch. Per-process and per-core histories are kept only in memory.

Select **Settings → Accent palette** to choose Lime green (default), Glacier blue, Lilac, or Coral. The selection takes effect across the app and is saved for the next launch. Overview offers the power modes reported by the supported Lenovo driver. Performance and Custom require AC power. Active local desktop sessions can change power modes and save or reapply fan curves without a password prompt. The hardware service still validates these operations and checks readback. The installed app starts collecting readings at desktop login without opening a window or adding a tray icon. Open Legion Console from the app launcher to see the history collected so far. Background telemetry polls every five seconds. Process and per-process GPU sampling runs while the Processes tab is visible. Closing the window returns it to the background. Press Ctrl+Q in the app to stop it.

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

CTest covers counter resets and elapsed-time rates, missing readings, PID reuse protection, simulator paths, and the monitoring widgets. To run the widget checks in a Fedora desktop session, use the platform and scale you want to verify.

```sh
QT_SCALE_FACTOR=1.25 build/monitor_pages_test -platform wayland
QT_SCALE_FACTOR=1.25 build/monitor_pages_test -platform xcb
```

Set `LEGION_MONITOR_TEST_LIVE=1` to include read-only checks against the current machine. The checks exercise the 650 × 480 minimum logical window, maximize and restore, long names, and both hybrid and discrete-only GPU layouts.

## Fedora RPM

Build the package with `rpm-build` installed.

```sh
cpack --config build/CPackConfig.cmake -G RPM -B build/packages
sudo dnf install ./build/packages/legion-console-0.2.0-*.rpm
```

Open **Legion Console** from the application menu. The package installs the app, launcher, icon, and D-Bus-activated hardware service with its Polkit actions. LenovoLegionLinux is managed independently. The RPM is built for the Fedora release and architecture of the build host.

## Physical read-only smoke test

1. On the test laptop, confirm the model, BIOS, kernel module, and CLI detection on the Diagnostics tab. Copy the report and check that it excludes serial numbers and the home directory path.
2. Launch with no flags. Confirm that CPU usage begins updating after the second poll. Check battery charge, CPU temperature, and fan speed against the corresponding Linux readings.
3. Check the CPU and Memory graphs, verify that the detected GPU has its own view, and inspect a process without sending a signal. Compare an active interface's throughput with its link speed. On Storage, check drive activity and mounted volume space.
4. Leave the app open for at least 20 seconds. Open History, select a metric, and export CSV. Check timestamps, units, and unavailable readings. Close and reopen the live app and verify that its recent history is retained.
5. Repeat the window checks from the Verification section on both display backends. Run a simulator scenario and confirm the dashboard labels its data as simulated.


## Battery conservation smoke test

The write control is gated to model 83JC with BIOS PQCN26WW and the expected LenovoLegionLinux interfaces. The Overview displays the confirmed conservation state. Enabling conservation requires rapid charging to be off.

1. With the RPM installed, open Legion Console in an active desktop session. Record model, BIOS, and current conservation state. Verify that rapid charging is disabled before a test that will enable conservation or restore an enabled setting.
2. In Overview, use the conservation button and cancel the Polkit prompt once. Confirm that the original reading remains.
3. Use the button again, approve the prompt, and compare the refreshed reading with `legion_cli batteryconservation-status`.
4. Restore the original setting through the same button and verify it again. Record both changes and the restoration result.
