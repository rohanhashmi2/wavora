# Wavora

Wavora is a local-first lighting controller built around an ESP32 and a CC1101 radio. This milestone archives the original Arduino sketches and project documentation. There is no web app or hub API yet.

## Repository layout

- [RF controller](firmware/legacy/RF_CONTROLLER/RF_CONTROLLER.ino) — original Wavora V2 sketch, including the LED strip temperature-cycle patch.
- [Frequency scanner](tools/frequency-scanner/FREQUENCY_SCANNER/FREQUENCY_SCANNER.ino) — original RSSI scanning sketch.
- [Pulse capture](tools/pulse-capture/PULSE_CAPTURE/PULSE_CAPTURE.ino) — original manual pulse capture sketch.
- [RF reference](docs/rf-reference.md) — hardware, wiring, verified settings, and device limitations.
- [Architecture](docs/architecture.md), [design system](docs/design-system.md), and [handoff](docs/handoff.md) — roadmap, proposed UI, and milestone evidence.
- [Project instructions](AGENTS.md), [UI skill](.cursor/skills/wavora-ui/SKILL.md), and [starter kit notes](START-HERE.md).

## Arduino prerequisites

The [RF reference](docs/rf-reference.md) records Arduino IDE 2.3.11, Espressif Arduino ESP32 board package 4.0.0, RadioLib 8.0.0, and the **DOIT ESP32 DEVKIT V1** board selection. Open the desired `.ino` directly in Arduino IDE; its immediate parent folder matches the filename stem. The documented serial rate is 115200 baud. See the RF reference for wiring and hardware precautions.

Milestone 1 did not build, upload, or run the sketches on hardware. No repository license has been selected.
