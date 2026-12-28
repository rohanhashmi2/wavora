# Wavora — RF engineering reference

Atmosphere, engineered.

Updated December 25, 2026. Supersedes the December 16 LUMI reference; retain the original as a historical snapshot. RF operation and calibration verified by the hardware owner; the web application and synchronization engine are not yet implemented.

## Hardware and tooling
- AITRIP ESP32-WROOM-32, 30-pin USB-C development board; selected board DOIT ESP32 DEVKIT V1.
- AOICRIE CC1101 433 MHz module with SMA antenna, female-to-female jumpers, USB-C data cable. Prototype shopping subtotal $31.09 before tax.
- Arduino IDE 2.3.11, RadioLib 8.0.0, Espressif Arduino board package 4.0.0, serial 115200 baud. Preserve this verified toolchain until an alternative builds and is hardware-tested.
- Never open or modify lamps; disconnect USB before rewiring, power CC1101 only at 3.3 V, attach antenna before transmitting.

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

Current stable IDs are independent of the editable display names and scene targets in [`HouseholdConfig.h`](../firmware/wavora/HouseholdConfig.h). The 4C.3D.2 ID migration did not change the RF bindings below. Frequencies are experimentally selected working values, not calibrated carrier measurements.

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

34 distinct device-specific RF commands: 8 each for three floor lamps; 10 for the strip. User reported all working, including global controls and software temperature cycling. The strip's cycle is not in sync with the floor lamps when starting states differ.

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

OOK via CC1101 asynchronous direct TX; nominal output power setting 0 dBm. Floor lamp: replace final bit LOW with frame gap. Strip: send all 24 complete bits, then 400 us HIGH followed by gap LOW. Keep tested timing and repetition behavior intact while refactoring. Five repeats verified to yield a single adjustment step. No continuous transmissions. One radio operation at a time.

Production transmission now encodes those same pulse widths into ESP32 RMT symbols at a 1 MHz tick, after the existing 10 ms LOW guard. The longest five-repeat command is 125 symbols; three reserved RMT blocks provide 192 symbols, including the driver EOF. `rmtWrite` waits at most 400 ms. Host traces confirm symbol/pulse equivalence with the legacy software transmitter; they do not measure on-air timing.

## Calibration and state limitations

- Floor lamps: six visible changes between min and max, both brightness and CCT; seven total levels. Strip: ten visible changes for each; eleven total levels. Counts verified on original remotes and Wavora.
- Corner manual specifies three cycle presets 3000/4500/6000 K and night preset 3000 K at 30% brightness. Do not extrapolate exact Kelvin or output at every step or assume spiral's absolute values are identical.
- Strip night mode blocks ordinary brightness adjustment until a temperature adjustment exits it (observed). Model this explicitly; do not silently change brightness or color. Restore a chosen normal CCT before adjusting brightness when necessary.
- Current strip software cycle: 2700 -> 4000 -> 6500 K; the next index resets to zero on manual warmer/cooler or night. Independent floor lamp native cycle can diverge. A global cycle does not synchronize starting states.
- Lamps are open-loop. A successful transmission is not an acknowledgment. State is estimated or unknown; remote use, missed packets and restarts may cause divergence. Do not infer actual power from saved desired state.
- Proposed normalized mapping: target index = round(p * (levels - 1)), p in [0,1]. Zero means minimum while powered on, not off. Brightness percentage is relative capability, not measured lumens. Temperature index is relative, not calibrated Kelvin.
- Resync: user-approved operation; use repeated endpoint commands (test clamping), then a bounded sequence of steps; avoid altering unaffected power or CCT/brightness unless explicitly requested. Verify endpoint behavior on physical hardware before marking calibrated.
- Temperature and brightness controls should not implicitly power on an off device; decide whether to defer or disable in the UI. Never claim state feedback we do not have.

### Milestone 2 device observations

- **Spiral lamp:** The owner observed that some temperature presets retained a lower brightness when cycling between presets. Per-temperature brightness memory is one hypothesis; the lamp's internal implementation is not confirmed.
- **LED strip:** The owner observed both warm and white variants of native night mode. In the observed sequence, `tw` produced warm normal light; `tn` produced white night light; another `tn` produced warm night light; `tc` produced cool white normal light; and `tn` then produced warm night light. Do not infer fixed alternation or assume a temperature change determines the next night-light color.
- **Group commands:** All eight group commands controlled all four lights in the owner's check. Matching absolute temperature and brightness across devices remains future lighting-engine work.

The [3A estimate model](architecture.md#estimated-lighting-state) uses the measured counts as ordinal native levels, not equal physical brightness increments or exact intermediate Kelvin values. The strip's three nominal preset commands do not establish native temperature indices or predict the next night-light color. The controller does not observe handheld remote commands or receive state feedback from the lamps.

### Owner observations for Milestone 3C

The owner made these observations using **2C.3**, not the 3C sequence implementation:

- All four lamps clamped at both brightness and temperature endpoints. Each floor lamp has seven levels (six steps); the strip has eleven levels (ten steps).
- Native temperature cycling exited night mode on all three floor lamps and restored adjustable brightness. A relative temperature adjustment exited night mode on the LED strip.
- The Spiral lamp was set to minimum brightness at its warm preset and maximum brightness at its cool preset. Revisiting the presets restored their respective brightness. This establishes that the settings cannot be assumed independent under those conditions, not how the lamp stores them. Apply temperature before calibrating or setting brightness after native preset cycling. Ordinary relative Warmer or Cooler commands are a separate case; see the [4C.5E observations](#milestone-4c5e-relative-temperature-observations).

These are observed lamp responses, not acknowledgments or instrument measurements. [3C calibration](architecture.md#individual-calibration-and-target-execution) uses these observations to establish estimated endpoints.

### Milestone 4C.5E relative temperature observations

The owner calibrated each tested lamp, set brightness to 50%, counted visible dimmer steps with the original remote, then repeated calibration and 50% brightness, changed temperature from Warm to Cool with the existing normalized temperature target, and counted dimmer steps again.

- Corner Left: 3 steps before, 3 after.
- Spiral Lamp: 3 before, 3 after.
- LED Strip: 5 before, 5 after.

Corner Right was not separately retested. The owner assumes equivalent behavior because it matches Corner Left's model. That assumption is provisional and still needs a hardware check.

These counts support brightness preservation during ordinary relative temperature adjustments under the tested normal-mode conditions. They are not RF acknowledgments, and they do not prove every brightness and temperature combination. Native preset cycling and night-mode transitions remain distinct from ordinary relative Warmer or Cooler commands. In separate [3C functional checks](handoff.md#owner-hardware-verification), the owner reported full calibration in 13 sends for Corner Right and 21 for the LED strip; the strip's 50% brightness target took five steps from the calibrated minimum. The 150 ms command gap worked during those checks. The final 50% brightness and 100% temperature values on all four lamps were Serial estimates, not measured output or evidence of cross-device matching.

## Diagnostic tools and original firmware

Preserve the actual saved sketches before making edits. The referenced historical filenames may have LUMI or WAVORA prefixes; import the user's real files and do not fabricate them.

- Frequency scanner: 433.5–434.5 MHz, 25 kHz step, 58 kHz RX bandwidth, 10 ms settle, 100 ms sampling each, sequential RSSI peak. Not a calibrated spectrum analyzer.
- Manual pulse capture: OOK async RX, 135 kHz bandwidth, GPIO4 polling (no continuous interrupts), 'c' trigger, RSSI threshold -65 dBm, 10 s timeout, 100 ms window, max 600 pulses; use the frequency in the registry. Print H/L durations.
- Current Wavora Serial input: device `1/2/3/4/a` (Light01–Light04 or all); actions `1/0/+/-/w/c/t/n` (on/off/brighter/dimmer/warmer/cooler/cycle/night); `m` prints the menu. `4t` cycles the strip; `at` cycles all but does not synchronize starting states. Use newline at 115200. Archived sketches retain their original syntax.
- Serial Monitor previously froze with malformed output; power cycling, a bare ESP32 test and reassembly recovered it. Root cause unknown. Do not claim resolved.
- Manual success reports establish hardware behavior, not a CI test or a comprehensive RF compliance assessment.

## Development status
The original controller and diagnostic sketches are preserved. The owner reported successful upload, flash verification, and [physical command checks](handoff.md#milestone-2-physical-verification) on committed 2C.3. The [current modular sketch](../firmware/wavora/wavora.ino) passed 3C host regression tests, owner IDE Verify, and owner-reported hardware checks of calibration and target execution. Corrupted Serial startup output recurred during the 3C upload; the board subsequently became responsive, but the cause remains unresolved. After later intermittent misses with the software transmitter and Wi-Fi enabled, the owner completed a hardware A/B/A comparison and then verified the production RMT firmware. Those checks are recorded in the [RMT closeout](handoff.md#rmt-verification-closeout). The owner also [physically verified all six default scenes](handoff.md#4c3d3a-hardware-closeout) on that production RMT firmware, checking explicit power states and brightness against expected native levels with the original remotes. Those checks are owner-reported hardware verification. They do not establish instrument-measured waveform timing, long-duration reliability, or lamp acknowledgment. [4C.3D.3B](handoff.md#4c3d3b-hardware-closeout) allows a scene to omit a device; omission leaves that device unchanged and does not alter RF words or timings. The owner verified an isolated sparse fixture and restored production firmware. During Gaming, Corner Right showed a temperature-estimate discrepancy; additional warmer commands changed its physical temperature, and a later reset and scene recalibration succeeded. The cause remains unresolved. These checks do not establish perfect RF reliability, instrument-measured waveform timing, long-duration reliability, or lamp acknowledgment.

The [standalone ESP32 web interface and local API](architecture.md) are planned, not implemented. Do not replace the running firmware until the owner chooses to flash and can verify it on hardware.
