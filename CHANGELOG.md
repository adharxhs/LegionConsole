# Changelog

This log describes changes in the Fedora RPM builds.

## 0.2.0

### Fedora RPM build 23

- Reduced system sampling to five seconds in the background and limited process sampling to the Processes tab.
- Added persistent system history with up to 24 hours of recorded data, recent live graph restoration, and background SQLite reads, writes, and CSV export.
- Added fan-curve readback details after partial writes and restoration for compatible shared RPM targets. Already-active Custom mode is detected on startup without triggering a reapply.
- Verified complete readback for shared target requests that require no writes.

### Fedora RPM build 22

- Kept the CPU utilization meter on the left and logical CPUs on the right at narrow window sizes, with history below.
- Corrected time ranges, units, and tick placement across graphs. GPU history uses separate utilization and temperature axes, and the fan curve spaces steps by temperature.
