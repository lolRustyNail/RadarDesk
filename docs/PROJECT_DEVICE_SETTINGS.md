# Portable project device settings (v5)

Opening a device-first v5 project is a configuration operation, not device
discovery, authentication, or a command to connect or transmit. The inner
`deviceSettings` objects are checked before the current scene is reset or any
registry, control or device configuration is replaced.

If a nonempty CAN or UART format is malformed, the open operation fails with the
incoming profile's display name and a format-specific explanation. The current
project is left in place, including its bindings, layout, trace filters, offline
send drafts and device settings. Correct a copy of the invalid project before
trying again. RadarDesk does not silently replace a malformed format with default
bit rates or report a successful project load.

- Missing per-device format or an entirely empty object retains the existing
  safe offline default. Existing older project migration is unchanged.
- CAN schema 1 describes both channel indices exactly once, with numeric
  integral arbitration/data rates from the same existing choices as the CAN
  form, and Boolean channel-enabled and ISO/non-ISO flags. The form and
  preflight use the same parser.
- UART schema 1 describes integral baud (300–4,000,000), data bits (5–8),
  stop bits (1 or 2) and parity (N/E/O). A build without Qt SerialPort
  validates the same schema and can save a valid dormant format without
  pretending that the adapter is present.
- Only these portable values are applied. Extra legacy/runtime fields do not
  restore a connection, SDK path, transmit mode/permission, physical termination
  write, pending request or automatically open any adapter. Ethernet remains
  a planned profile. Existing connection/busy and authorization guards are
  not changed.

## Regression plan

The added source coverage runs in the existing `workspace_registry_tests`
(pure JSON, no adapter) and `workspace_gui_smoke` (the ordinary Qt Widgets
application through `MainWindow::openProject` / `saveProject`). The native
smoke includes valid non-default round trips, empty/omitted settings, valid
dormant UART retention, six malformed inner formats and distinct incoming
profile names, unchanged active control/layout/binding and draft snapshots,
native widget identity, no scene-reset/TX/stop notifications, locked and
disconnected adapters, and SHA-256 of both original input projects. The
existing legacy, busy and replay gates remain. The pure tests also exercise the
exact supported CAN timing set, UART format limits, both index orderings,
missing/incorrect field types and atomic parse output on failure.

Actual integrated local verification (Qt6.8.2 / GCC14.2 Release, Qt
SerialPort enabled): 358/358 pure checks and 70/70 direct native workspace
checks at ordinary and 125% density with real screenshots (63/63 each in
CTest). Complete integrated serial CTest 85/85, 372.61 s. An independent
build of the exact source with Qt SerialPort disabled has no Qt6SerialPort
runtime dependency; focused registry and two native workspace CTests passed
3/3 in 9.67 s (358 pure, 59/59 each native), including valid dormant format
round-trip and atomic rejected UART mutations. The full disabled-SerialPort
suite was not run. Hosted Windows/Linux candidate CI remains the promotion
gate. These fixtures do not connect physical CAN or serial hardware.
[Full verification](../TESTING.md).
