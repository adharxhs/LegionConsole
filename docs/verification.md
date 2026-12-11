# Verification

## Automated checks

Run from a configured desktop build:

```sh
cmake --build build
ctest --test-dir build --output-on-failure
```

CTest covers the simulator, Linux counter rates and missing data, process identity, charging and fan validation, desktop controls, history migration and restart restoration, and the monitoring widgets. The [Qt-free build](installation.md#build-the-monitoring-backend-without-qt) runs the core telemetry and system-monitoring tests.

To exercise the monitoring layout under both Qt display backends, run this in a desktop session that provides the corresponding display servers:

```sh
QT_SCALE_FACTOR=1.25 build/monitor_pages_test -platform wayland
QT_SCALE_FACTOR=1.25 build/monitor_pages_test -platform xcb
```

Also check the default scaling, the 650 × 480 minimum logical window, maximize and restore, long device names, and hybrid and discrete-only GPU layouts. Set `LEGION_MONITOR_TEST_CAPTURES` to a writable directory if you need screenshots from the widget tests.

## Physical read-only checks

```sh
QT_SCALE_FACTOR=1.25 LEGION_MONITOR_TEST_LIVE=1 \
  build/monitor_pages_test -platform wayland resizesAndRendersEveryMonitoringTab
```

1. Confirm the model, BIOS, desktop platform, and driver detection in **Diagnostics**. Record the build and kernel along with your observations.
2. Check CPU, RAM, GPU, network, and drive activity against the readings exposed on the host. Check battery temperature when the system reports a compatible sensor. Inspect a process without signaling it.
3. Verify that a suspended discrete GPU stays suspended during idle sampling where the driver exposes its runtime state. Do this separately from a GPU workload test.
4. Open **Storage**, select a drive, and use **Check Health**. Record whether a fresh reading, cached reading, or unavailable status appears.
5. In an RPM installation, check background collection after login. Open the launcher, close the window, and reopen it to check retained readings. Use **Ctrl+Q**, relaunch, and check that recent system readings survive a full restart. Verify that the History time range and CSV export reflect available readings.

On the primary LOQ, the live Custom editor test checks draft editing without applying the draft. Run it when the device is already in Custom mode, connected to AC, and exposes the compatible fan curve:

```sh
QT_SCALE_FACTOR=1.25 LEGION_FAN_EDITOR_TEST_LIVE=1 \
  build/desktop_pages_test -platform wayland showsOneHotEndpointAndEditableSharedSlidersOnLiveLoq
```

## Authorized hardware write checks

Run deliberate physical write checks only when authorized. Record the model, BIOS, original value, requested value, readback, and restoration result. Keep AC connected for Custom tests and preserve the original fan curve before applying a change.

- **Battery conservation.** Record its original state and confirm rapid charging is off before enabling conservation. Cancel the first Polkit prompt and read back the original state. Authorize a small test by switching the setting, verify the new state in the app and via `legion_cli batteryconservation-status` if the installed CLI supports it, then restore and verify the original state.
- **Power profiles.** Switch to an available profile, verify the active mode, then restore the original mode and verify it. Check that reopening the app preserves the active mode.
- **Custom fan targets.** Use a compatible shared curve and a small RPM edit. Verify the table after applying and after restoring. Test partial failures, clamping, and stale tables with driver fixtures. Record physical recovery as verified only after a supported restore completes and the full table matches its original snapshot.

When reporting results, distinguish automated checks, simulator behavior, live reads, and physical writes. A passing draft-editor test establishes that the UI accepted a change without establishing firmware write support.
