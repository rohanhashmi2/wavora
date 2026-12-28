# RF engineering reference

This reference documents the experimentally identified RF commands, hardware wiring, waveform parameters and observed behavior of the four supported lights. Wavora operates without opening or modifying the fixtures. The RF link is open-loop: the controller does not receive lamp acknowledgments or state feedback.

## Hardware and tooling

- AITRIP ESP32-WROOM-32, 30-pin USB-C development board; Arduino board target DOIT ESP32 DEVKIT V1.
- AOICRIE CC1101 433 MHz module with SMA antenna, female-to-female jumpers and USB-C data cable.
- Arduino IDE 2.3.11, Espressif Arduino ESP32 board package 4.0.0 and RadioLib 8.0.0 as the specified dependency version. Confirm the installed RadioLib version when reproducing the build.
- USB Serial: 115200 baud, LF or CRLF line endings.

Disconnect USB before rewiring. Supply the CC1101 with 3.3 V only. Attach its antenna before transmitting. Operate only compatible lights under your control.

| Wire | ESP32 | CC1101 |
|---|---|---|
| Black | GND | 1 GND |
| Red | 3V3 | 2 VCC |
| Yellow | GPIO4 | 3 GDO0 |
| Orange | GPIO5 | 4 CSN |
| Blue | GPIO18 | 5 SCK |
| Green | GPIO23 | 6 MOSI |
| Purple | GPIO19 | 7 MISO |
| Gray | GPIO27 | 8 GDO2 |

## Device registry

Stable device IDs and RF bindings are independent of the editable display names and scene targets in [`HouseholdConfig.h`](../firmware/wavora/HouseholdConfig.h). Frequencies are experimentally selected working values, not calibrated carrier measurements.

| Stable ID | Initial display name | Address | Frequency (Hz) | Brightness levels | CCT levels | Protocol |
|---|---|---|---:|---:|---:|---|
| light-01 | Corner Right | 0x98CA | 433925000 | 7 | 7 | floor-ook |
| light-02 | Corner Left | 0x9E0C | 433925000 | 7 | 7 | floor-ook |
| light-03 | Spiral Lamp | 0x08C5 | 433925000 | 7 | 7 | floor-ook |
| light-04 | LED Strip | 0xBE5C | 434025000 | 11 | 11 | strip-ook |

All commands 24 bits, MSB first. Working convention: short/long HIGH duration encodes 0/1, respectively. The address is the first 16 bits, action the last 8, for the commands observed. Manufacturer protocol names and any wider packet structure are unknown.

| Action | Corner Right | Corner Left | Spiral | LED Strip |
|---|---|---|---|---|
| On | 0x98CA41 | 0x9E0C41 | 0x08C541 | 0xBE5C01 |
| Off | 0x98CA1A | 0x9E0C1A | 0x08C51A | 0xBE5C02 |
| Brighter | 0x98CA2F | 0x9E0C2F | 0x08C52F | 0xBE5C0D |
| Dimmer | 0x98CA3C | 0x9E0C3C | 0x08C53C | 0xBE5C0F |
| Warmer | 0x98CA82 | 0x9E0C82 | 0x08C582 | 0xBE5C04 |
| Cooler | 0x98CA77 | 0x9E0C77 | 0x08C577 | 0xBE5C05 |
| Cycle CCT | 0x98CA5E | 0x9E0C5E | 0x08C55E | Software cycle |
| Night | 0x98CA65 | 0x9E0C65 | 0x08C565 | 0xBE5C12 |
| 2700 K | — | — | — | 0xBE5C07 |
| 4000 K | — | — | — | 0xBE5C09 |
| 6500 K | — | — | — | 0xBE5C0C |

34 distinct device-specific RF commands: 8 each for three floor lamps; 10 for the strip. The commands were functionally tested, including group control and software temperature cycling. The strip's cycle is not synchronized with the floor lamps when starting states differ.

## Transmission timings (microseconds)

| Parameter | Corner Right | Corner Left | Spiral | LED Strip |
|---|---:|---:|---:|---:|
| HIGH 0 | 700 | 700 | 700 | 400 |
| HIGH 1 | 1800 | 1800 | 1800 | 1200 |
| LOW 0 | 400 | 400 | 400 | 1200 |
| LOW 1 | 400 | 400 | 400 | 400 |
| Frame gap LOW | 8420 | 8400 | 8080 | 12200 |
| Extra sync HIGH | None | None | None | 400 |
| Repetitions | 5 | 5 | 5 | 5 |

OOK via CC1101 asynchronous direct TX; nominal output power setting 0 dBm. Floor lamp: replace final bit LOW with frame gap. Strip: send all 24 complete bits, then 400 us HIGH followed by gap LOW. Five repetitions were observed to yield a single adjustment step. No continuous transmissions. One radio operation at a time.

Production transmission encodes those same pulse widths into ESP32 RMT symbols at a 1 MHz tick, after the existing 10 ms LOW guard. The longest five-repeat command is 125 symbols; three reserved RMT blocks provide 192 symbols, including the driver EOF. `rmtWrite` waits at most 400 ms. Host traces confirm symbol/pulse equivalence with the legacy software transmitter; they do not measure on-air timing.

## Native lighting levels and mode behavior

The supported native indices describe ordinal steps, not measured lumens or calibrated Kelvin.

- Floor lamps: six visible changes between minimum and maximum brightness and color temperature, giving seven levels in each dimension.
- LED strip: ten visible changes in each dimension, giving eleven levels.
- All four lamps were observed to clamp at both endpoints.
- The corner lamp manual specifies native cycle presets of 3000/4500/6000 K and a night preset of 3000 K at 30% brightness. Intermediate levels and the Spiral Lamp's absolute values have not been instrumentally established.
- Native temperature cycling exits night mode on the floor lamps. A relative temperature command exits night mode on the LED strip, enabling ordinary brightness adjustment. Do not infer an exact temperature index from a mode transition.
- The strip's software cycle sends nominal 2700, 4000 and 6500 K presets; its next index resets to zero on manual warmer/cooler or Night. This is an internal sequence index, not a measured lamp state. A group cycle does not synchronize different starting states.
- The LED strip exhibited both warm and white native night-mode variants. The observed colors do not establish a predictable alternation or a fixed relationship to the preceding temperature.

### Brightness and color temperature interactions

The Spiral Lamp retained different brightness levels when revisiting warm and cool native cycle presets. This demonstrates that brightness and temperature cannot be assumed independent during preset cycling; it does not establish the lamp's internal storage mechanism. Apply temperature before calibrating or setting brightness when cycling presets.

Ordinary relative Warmer/Cooler commands in established normal mode behave differently. At calibrated 50% brightness, visible dimmer steps to minimum were counted before and after a Warm-to-Cool target:

| Device | Before | After |
| --- | ---: | ---: |
| Corner Left | 3 | 3 |
| Spiral Lamp | 3 | 3 |
| LED Strip | 5 | 5 |

Corner Right uses the same behavior rule as Corner Left; the separate before/after dimmer count was not recorded for Corner Right. Subsequent functional checks confirmed brightness preservation during individual and global temperature changes. These observations support preserving known brightness estimates under established normal-mode prerequisites; they do not establish every brightness/temperature combination or physical light output.

## Calibration and state limitations

[System architecture](architecture.md#estimated-lighting-state) defines the state estimation and native level mapping rules. Zero percent brightness is minimum brightness while powered on, not Off. Neither normalized dimension is a calibrated physical measurement.

Resync homes one or both dimensions using bounded endpoint commands. Full calibration establishes warmest temperature and minimum brightness; brightness-only calibration preserves temperature intentionally and requires established normal mode. Neither implicitly powers on a device.

Observed full calibrations used 13 sends on Corner Right and 21 on the LED strip; the strip's 50% brightness target took five steps from minimum. The inter-command gap is 150 ms, outside the RF waveform. Calibration establishes estimated endpoints following successful local sends, not acknowledged physical state.

Original remotes, missed commands, and power interruptions can invalidate estimates. Relative commands can fail to affect a physical lamp despite a successful local send. Native preset cycling, Night light and uncertain transmissions remain distinct from known normal-mode relative adjustments.

## Diagnostic tools

| Tool | Purpose |
| --- | --- |
| [Frequency scanner](../tools/frequency-scanner/FREQUENCY_SCANNER/FREQUENCY_SCANNER.ino) | Scan 433.5–434.5 MHz in 25 kHz steps, 58 kHz RX bandwidth, 10 ms settling and 100 ms sampling per frequency. Reports sequential RSSI peaks, not calibrated spectrum measurements. |
| [Pulse capture](../tools/pulse-capture/PULSE_CAPTURE/PULSE_CAPTURE.ino) | OOK asynchronous RX, 135 kHz bandwidth, GPIO4 polling, `c` trigger, −65 dBm RSSI threshold, 10-second timeout, 100 ms capture window and at most 600 pulses. Reports HIGH/LOW durations. |
| [Legacy controller](../firmware/legacy/RF_CONTROLLER/RF_CONTROLLER.ino) | Original software-timed transmitter retained as a reference for waveform and command parity. |

The production controller provides USB Serial diagnostics and recovery; see the [radio recovery guide](radio-recovery.md) for command syntax. Diagnostic sketches are separate from production firmware.

## Verification

The firmware uses hardware-timed RMT transmission, with host tests comparing native symbols and pulse sequences to the original software-timed reference. Functional checks covered supported commands, calibration, all six scenes and device exclusions. Short hardware comparisons supported using RMT instead of software-timed transmission with Wi-Fi.

Intermittent physical/estimate discrepancies and occasional corrupted Serial startup output remain unresolved. The current system is not represented as having instrument-measured on-air timing, acknowledged delivery or established long-duration reliability. See [testing](testing.md) for verification scope and test commands.
