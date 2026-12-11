# Contributing

Start with the [build instructions](docs/installation.md) and reproduce the issue in the simulator where possible. For hardware-specific changes, note the model, BIOS, distribution, desktop, and whether the behavior is simulated, read-only, or verified with a hardware write and readback.

## Implementation

- Keep Qt widgets separate from Linux telemetry and hardware-specific rules. Reuse the existing adapters and represent missing readings explicitly.
- Leave sensors or controls unavailable when their driver or permission requirements are unmet. Preserve capability checks, bounded worker operations, and the guard against waking a suspended NVIDIA GPU.
- For hardware writes, validate the requested value and current state in the owning service. Cover failure, stale data, and partial readback where applicable. Retain the current permissions and use the existing D-Bus boundary for privileged operations.
- Keep changes focused. Update the corresponding guide when a feature, dependency, or compatibility requirement changes.

## Verification and review

Run the relevant [verification checks](docs/verification.md) and report the commands and results. Use the simulator or fixtures for writes during routine development. If a physical write is required, verify the original value, result, and restoration.

Make small, reviewable commits. Keep generated packages, databases, settings, screenshots, and machine-specific reports outside Git. In a bug report or proposed change, include the expected behavior, the actual behavior, and the shortest reproduction steps you have.
