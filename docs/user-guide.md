# User guide

## Monitoring

- **Overview** puts CPU, GPU, and RAM utilization first. It also shows thermals, fan and battery readings, and available power profiles. Integrated graphics appears only when detected.
- **CPU** shows the overall utilization meter, per-logical-CPU utilization and clock speeds, and the combined utilization graph. Select a logical CPU to open its own history.
- **Memory** shows separate RAM and swap meters and histories, with used, available, total, and cache readings where applicable.
- **GPU** gives each detected adapter its own view. Utilization, temperature, power, and VRAM or shared memory depend on the driver. Temperature and utilization use separate axes where both appear in a graph.
- **Processes** supports search, sortable columns, and flat and tree views. Select a process for its recent CPU and resident memory graphs. Click the selected row again to clear it. One fully utilized logical CPU is 100%, so a multithreaded process can exceed 100%. Use **End process** for SIGTERM or **Force stop…** for a confirmed SIGKILL. Linux applies your account's normal permissions.
- **Network** shows Ethernet and Wi-Fi throughput, interface state, and Wi-Fi link details where available. Throughput is measured traffic. Link speed is the negotiated connection rate. The Wi-Fi radio control uses NetworkManager.
- **Storage** separates physical drive I/O, operations and active time from mounted-volume space. Aggregate I/O counts each physical drive once. Select a drive and click **Check Health** to request SMART data through UDisks2. The panel distinguishes a fresh reading from cached data where available. NVMe endurance used is a wear indicator. Review it alongside spare capacity, media errors, and critical warnings.

## Controls

- **Battery & Power** shows power profiles, battery readings and, on supported hardware, conservation mode. Performance and Custom require AC power. Conservation can be enabled when rapid charging is confirmed off.
- **Fans** shows speed history for the active profile. In **Custom**, a supported device exposes the curve editor. The first threshold defaults to 45°C for a new compatible draft. Adjustable RPM targets move in 100 RPM steps. Neighboring targets can move to keep the curve ordered. The hottest target is fixed.
- **Display & Lighting** offers screen brightness and keyboard backlight when the desktop exposes them. The connected display and refresh-rate list is read-only.
- **Audio** adjusts volume or mute for the default output and microphone via WirePlumber.

Use **Save curve** to review and confirm the custom fan curve. Legion Console checks what the hardware accepted and remembers a verified curve for future transitions into Custom. A partial write shows the readback where available. **Restore previous targets…** appears when the previous shared RPM targets can be restored through the supported path and the hardware thresholds are unchanged. See [hardware compatibility](compatibility.md#lenovo-hardware-controls).

## History and background collection

Installed builds start collecting at desktop login without opening a window. Closing the window leaves the collector running. Open the launcher to show it again or press **Ctrl+Q** to exit. Background system sampling runs every five seconds. Process sampling runs only while the Processes tab is visible.

The monitoring tabs restore up to five minutes of recent system readings. **History** shows a combined CPU, GPU, and fan chart and offers individual recorded metrics for up to 24 hours. Choose a metric and time range, then hover over a plot or use the arrow keys while it has focus to inspect readings. Gaps indicate missing readings or an interruption in collection. **Export CSV** saves recorded metrics for the selected range with UTC timestamps. Per-core and per-process histories are held in memory.

## Settings and local data

Use **Settings** to choose the accent palette, switch between 12-hour and 24-hour clocks, or hide Overview panels. Lime green and the 12-hour clock are the defaults.

The live app stores `settings.ini` and `telemetry.sqlite` in the Qt application data directory, normally `$XDG_DATA_HOME/Legion Console/` or `~/.local/share/Legion Console/`. Settings include the last saved Custom fan curve. Review exported data before sharing it. It can include interface or device identifiers and system activity.
