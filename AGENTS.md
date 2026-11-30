# Legion Control Center

Build an original Linux desktop utility for monitoring and configuring Lenovo Legion and LOQ laptops. Use C++20, Qt 6 Widgets, CMake, Ninja, and Qt Test with CTest.

## Git ownership

1. Manage Git as part of implementation. Initialize the repository if needed, then inspect the branch, status, and existing diff before editing. Preserve user changes and stage only files or hunks that belong to the task.
2. Commit frequently at coherent, verified checkpoints. Make a local commit after each independently reviewable increment, such as a working simulator slice, a backend adapter with its tests, or a packaging fix. Commit completed work before moving to an unrelated change or ending the task.
3. Review the staged diff, run the checks relevant to the change, and use an imperative commit subject that describes the outcome. Keep generated builds, packages, telemetry, and machine-specific data out of Git. Ask before publishing, rewriting shared history, or discarding work.
4. Finish by checking Git status and reporting the commit hashes, verification results, and any remaining changes or Git blockers.

## Architecture

- Keep the hardware domain and capability discovery independent of widgets. Share confirmed state and telemetry across pages. Poll off the GUI thread, bound polling and subprocess lifetimes, and handle suspend and resume.
- Integrate LenovoLegionLinux through adapters for the installed `legion_cli`, sysfs, and hwmon interfaces. Discover what the installed CLI supports before invoking it. Isolate standard Linux and optional NVIDIA, OpenRGB, HID, and compositor integrations so monitoring and diagnostics can degrade independently.
- Run the GUI as the logged-in user. Route privileged operations through a small system D-Bus service with a typed, versioned API and Polkit authorization. Validate arguments and target devices in the service. Use administrator-controlled executable paths and structured arguments. Expose only explicit operations.
- Use XDG directories for preferences and bounded SQLite telemetry history. Enforce a single GUI instance and handle restart cleanly. Keep driver management separate from packaging and leave DKMS, Secure Boot, and MOK enrollment under system administration.

## Hardware behavior

- Discover read and write capabilities separately. Gate sensitive controls on verified support for the detected model, BIOS, interface, and applicable power conditions. Show why unavailable controls are disabled.
- For a write, recheck capability, validate bounds and target, authorize, apply, and read back where supported. Distinguish confirmed success, rejection, partial application, and unknown outcome. Require verified defaults and known recovery behavior before exposing restore or firmware operations.
- Treat hardware as authoritative. Keep drafts separate from confirmed settings and refresh after external changes, failures, reconnects, and resume. Distinguish zero, missing, stale, and unsupported readings. Attribute GPU metrics to the correct PCI device and avoid waking a suspended dGPU for telemetry.
- Use the simulator for routine development and tests. Exercise permission denial, stale readings, missing dependencies, timeouts, disappearing devices, and readback mismatches. For deliberate physical write tests, record the model, BIOS, original value, resulting value, and restoration result.

## Delivery and verification

- Start with the read-only shell, simulator, dashboard, history, diagnostics, and Fedora RPM. Verify the GUI on Wayland and X11 at integer and fractional scaling through launch, resize, maximize, restore, close, and reopen.
- The first physical target is Fedora KDE on a Lenovo LOQ 15ARP9 (83JC), BIOS PQCN26WW, with AMD integrated graphics, NVIDIA discrete graphics, Secure Boot, and an existing signed `legion_laptop` DKMS module. Discover capabilities at runtime. Verify live telemetry and one authorized battery conservation change with readback and restoration before testing power-profile switching.
- Add fans, lighting, GPU, display, and firmware controls in stages. Record whether each operation is simulated, read-only, or physically verified. Test another distribution, desktop environment, and supported laptop before claiming broad compatibility.
- Deliver reproducible build instructions, a simulator launch command, automated tests, an installable Fedora RPM, and a physical-device smoke checklist. Keep the install layout suitable for later Debian packaging. Report GUI, simulated backend, and real-hardware verification separately.

## Repository tools

When the user invokes `/graphify`, read and follow the installed Graphify skill before starting the requested work.
