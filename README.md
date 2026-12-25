# Wavora

*Atmosphere, engineered.*

Wavora is a local-first RF lighting controller built around an ESP32 and a CC1101 radio.

## Current firmware

The [modular Arduino sketch](firmware/wavora/wavora.ino) controls supported lamps and an LED strip through the Serial Monitor. It preserves the legacy RF commands and Serial behavior while separating the device registry, action definitions, protocol constants, and strip temperature-cycle state. Lamp state is not confirmed by the radio.

The modular sketch compiled in Arduino IDE, and host regression tests matched the legacy command and GPIO call traces. **Physical verification of the modular firmware remains pending.**

## Hardware and Arduino setup

- Hardware: ESP32-WROOM-32 development board, CC1101 433 MHz module with an antenna, jumper wires, and a USB data cable. See the [RF reference](docs/rf-reference.md) for wiring and precautions, including the CC1101's 3.3 V supply.
- Documented toolchain: Arduino IDE 2.3.11, Espressif Arduino ESP32 board package 4.0.0, and RadioLib 8.0.0. Select **DOIT ESP32 DEVKIT V1** and open `firmware/wavora/wavora.ino`. Use **Verify** to compile without uploading. The Serial Monitor uses **115200 baud** and **Newline**.

## Repository layout

- [`firmware/wavora/`](firmware/wavora/) — modular controller.
- [`firmware/legacy/`](firmware/legacy/) — preserved original Arduino controller.
- [`firmware/tests/`](firmware/tests/) — [host parity test](firmware/tests/verify_legacy_parity.py) using Python 3 and a C++11 compiler; see the [handoff](docs/handoff.md) for the recorded invocation and results.
- [`tools/`](tools/) — original [RSSI frequency scanner](tools/frequency-scanner/FREQUENCY_SCANNER/FREQUENCY_SCANNER.ino) and [manual OOK pulse capture](tools/pulse-capture/PULSE_CAPTURE/PULSE_CAPTURE.ino) sketches.
- [`docs/`](docs/) — RF reference, architecture, UI design, and milestone evidence. Contributor guidance lives in [AGENTS.md](AGENTS.md) and the [Wavora UI skill](.cursor/skills/wavora-ui/SKILL.md).

## Planned: standalone ESP32 web interface

The approved [architecture](docs/architecture.md) calls for the ESP32 to serve a static React/Vite frontend and a same-origin embedded C++ REST API. LittleFS is proposed for web assets, NVS for settings, and `wavora.local` for local access with an IP fallback. No laptop or external server will be needed at runtime. The frontend, networking, and API are not implemented yet.

No repository license has been selected.
