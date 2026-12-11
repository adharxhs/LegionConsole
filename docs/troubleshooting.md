# Troubleshooting

## The launcher opens an older version

Press **Ctrl+Q** in Legion Console, then reopen it from the desktop launcher. Closing the window leaves the process active for background collection. You can compare the package version and the CLI version with:

```sh
rpm -q legion-console
command -v legion-console
legion-console --version
```

If the desktop executable and privileged helper came from different builds, install the matching RPM and restart the app.

## A reading is unavailable

CPU utilization and real-time I/O require two counter samples. A counter reset, disappearing device, or interrupted collection can introduce a gap even if the next sample succeeds.

- **Battery temperature** appears only when Linux exposes a supported reading. Check **Diagnostics** for the hardware and driver identity.
- **GPU readings** can disappear while a discrete GPU is suspended. A GPU can also be detected while individual fields remain unsupported.
- **Process I/O or GPU usage** can be unavailable for other users' processes or drivers that omit per-process counters.
- **SMART** depends on UDisks2 and the selected drive. Use **Storage → Check Health** and check whether it reports a fresh sample, a cached sample, or no data. Some adapters expose disk activity while omitting SMART data.

## Power or fan controls are disabled

Check the model, BIOS, and driver in **Diagnostics**, then verify that the desktop session is active and the laptop is on AC power. The Custom fan editor requires Custom mode and an available verified fan interface. Hardware-level fan overrides can disable editing. For conservation, check whether rapid charging is enabled or the system cannot report its state. See [hardware compatibility](compatibility.md#lenovo-hardware-controls).

A partial fan write means the firmware table changed in some way or readback differed from the requested table. Review the requested and read-back steps before retrying. If **Restore previous targets…** is offered, it applies to the previous compatible shared RPM targets. If the table has changed again or the option is unavailable, check the current driver state before attempting another change.

## History is empty or stops updating

Wait for collection to begin and select a range containing the time the app was running. The combined chart stores dashboard telemetry, while individual metrics are available from the metric selector. A simulator session uses temporary in-memory history. If history cannot open or save, confirm the application data location is writable and the Qt SQLite plugin is present. The Fedora `qt6-qtbase` package supplies the SQLite plugin on the test system.

## Collect information for a bug report

Include the package version, session type, model, BIOS, affected tab, and short reproduction steps. Add the relevant part of **Diagnostics** and, for an upgraded install, note whether the app was fully restarted. For a helper error, capture the time and inspect the service log:

```sh
journalctl -b -u legion-console-hardware.service
```

For an SELinux report, include the relevant denial and its timestamp so it can be matched to the operation. Review screenshots and logs for account names, device identifiers, paths, and other details before sharing them.
