# Hardware compatibility

The primary validation target is the Lenovo LOQ 15ARP9 (83JC), BIOS PQCN26WW, with AMD integrated graphics, NVIDIA discrete graphics, and Fedora KDE. Desktop checks cover Wayland and X11 at normal and fractional scaling. The simulator covers hybrid and discrete-only layouts. Treat other hardware and desktop configurations as unverified unless their capabilities are detected and tested.

## Monitoring and desktop integrations

| Capability | Source or requirement |
| --- | --- |
| CPU, RAM, swap, process, network and physical-drive activity | Standard Linux interfaces including procfs and sysfs |
| Battery data and temperatures | Kernel power supply and hardware monitoring interfaces. Battery temperature appears when the battery exposes a compatible sensor. |
| GPU readings | Linux DRM and hwmon interfaces, with optional NVIDIA driver queries. The NVIDIA query runs only when all detected NVIDIA adapters can be verified as active. |
| Per-process I/O and GPU usage | Readable Linux process counters and driver support. GPU attribution may come from DRM client statistics or NVIDIA process monitoring. |
| Process termination | Linux PID descriptors and normal user permissions. An exited or reused PID is handled as an unavailable process. |
| Wi-Fi controls and connection metadata | NetworkManager. Basic network counters can come directly from Linux. |
| Drive health | UDisks2 with SMART support for the selected device. A sleeping ATA drive may return cached data or no data. |
| Screen brightness | KDE PowerDevil, including a reported safe brightness range |
| Keyboard backlight | An adjustable UPower keyboard backlight interface |
| Connected display modes | KDE `kscreen-doctor` |
| Audio volume and mute | WirePlumber `wpctl` and default audio devices |

## Lenovo hardware controls

- **Power profiles** require a supported Lenovo platform profile interface. The app discovers the driver's available choices. Performance and Custom require AC power.
- **Battery conservation** requires the verified Lenovo interface. The helper gates writes to model 83JC, BIOS PQCN26WW, and requires administrator authentication for an active local desktop session. Enabling conservation requires a confirmed reading that rapid charging is off.
- **Custom fan curves** require model 83JC, BIOS PQCN26WW, compatible LenovoLegionLinux hardware monitoring interfaces, AC power, and an active Custom profile without fan overrides. The two fans use a shared curve. The first threshold can be drafted at 45°C where the firmware table permits it, and the hottest RPM target remains fixed.
- **Fan recovery** is limited to compatible shared RPM targets with unchanged temperature thresholds. The helper checks the table again before restoring. Physical restoration verification requires a separate test on the applicable device. See [verification](verification.md#authorized-hardware-write-checks).

With the packaged Polkit defaults, active local desktop sessions can switch supported power profiles and edit the Custom fan curve without a password prompt. The application still checks the device, current state, and requested values. LenovoLegionLinux installation, driver updates, and Secure Boot module signing belong to the system's driver setup.
