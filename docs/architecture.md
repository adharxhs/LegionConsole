# Architecture

Legion Console uses C++20, Qt 6 Widgets, CMake, and Ninja. The Linux telemetry library can build without Qt. The desktop application runs as the signed-in user and delegates a small set of privileged writes to a separate system D-Bus service.

## Sampling and presentation

1. [The application entry point](../src/main.cpp) schedules polling with QtConcurrent and delivers completed samples to the GUI thread. System polling slows while the window is hidden. Process sampling is deferred between polls and paused outside the Processes tab.
2. [Linux telemetry](../src/linux_telemetry.cpp) reads aggregate and per-core CPU usage, power supplies, sensors, and adapter information. [System monitoring](../src/system_monitor.cpp) samples network and drive counters, memory, and the requested process counters. Rates use counter deltas and elapsed time. Counter resets or unfamiliar devices begin with a gap.
3. [The NVIDIA adapter](../src/nvidia_telemetry.cpp) enriches available device data after the runtime-state check. Desktop integrations for Wi-Fi, brightness, and audio use the installed desktop services through their own adapters.
4. [Monitoring pages](../src/monitor_pages.cpp) and [live graphs](../src/live_graph.cpp) display readings with units and sample timestamps. `LiveHistory` maintains bounded in-memory data. The simulator uses the same presentation paths and supplies its own readings and control outcomes.

Process actions use the PID and process start time to identify the selected process. The backend opens a PID descriptor and checks identity before signaling through it. The GUI and backend remain subject to normal Linux process permissions.

## History and settings

[History storage](../src/history.cpp) keeps the SQLite connection on its own worker thread. The worker batches writes, prunes readings older than 24 hours, serves graph queries, and writes CSV outside the GUI thread. The `samples` table contains combined dashboard telemetry and the `monitor_samples` table contains selected system and device series. Opening an older database adds the monitoring table while retaining the existing dashboard table.

Recent persisted readings seed the live graphs on startup. Longer individual metric charts use time buckets that keep endpoints and extrema while retaining recorded gaps. Per-process and per-core series stay in memory. Settings and the single-instance lock use the Qt application data directory alongside the history database.

## Hardware writes

[The hardware helper](../src/control/service.cpp) exposes explicit operations through the versioned `io.github.adharxhs.LegionConsole.Hardware1` D-Bus interface. The [bus policy](../packaging/io.github.adharxhs.LegionConsole.Hardware.conf) allowlists methods and the [Polkit policy](../packaging/io.github.adharxhs.LegionConsole.policy) defines authorization for active local sessions.

The helper validates device capability, bounds, and applicable conditions before writing, then reads back the resulting state. [Charging controls](../src/control/charging.cpp) and [fan-curve logic](../src/fan_curve.cpp) contain the device-specific behavior. The fan editor separates the draft from the applied table. A compatible recovery request uses a snapshot kept by the helper for the originating caller and verifies that the current table still matches the post-failure snapshot.

The user application can run without the helper for standard monitoring. Hardware controls become unavailable when the driver, helper, or desktop endpoint is unavailable.
