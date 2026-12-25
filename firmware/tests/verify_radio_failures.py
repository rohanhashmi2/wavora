#!/usr/bin/env python3
"""Inject deterministic RadioLib failures into the real Arduino sketch on a host."""

import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
from verify_legacy_parity import ARDUINO, SPI


ARDUINO_WITH_GPIO_OBSERVER = """
#pragma once
#define pinMode tracePinMode
#define digitalWrite traceDigitalWrite
#define delayMicroseconds traceDelayMicroseconds
#define delay traceDelay
#include "parity_arduino.h"
#undef pinMode
#undef digitalWrite
#undef delayMicroseconds
#undef delay
void observeMode(int pin, int mode);
void observeWrite(int pin, int level);
void observePulseDelay(unsigned int us);
void observeLoopDelay(unsigned long ms);
inline void pinMode(int pin, int mode) {
  observeMode(pin, mode);
  tracePinMode(pin, mode);
}
inline void digitalWrite(int pin, int level) {
  observeWrite(pin, level);
  traceDigitalWrite(pin, level);
}
inline void delayMicroseconds(unsigned int us) {
  observePulseDelay(us);
  traceDelayMicroseconds(us);
}
inline void delay(unsigned long ms) {
  observeLoopDelay(ms);
  traceDelay(ms);
}
"""

RADIOLIB = """
#pragma once
#include "Arduino.h"
constexpr int RADIOLIB_NC = -1, RADIOLIB_ERR_NONE = 0;
enum class RadioCall { Begin, Ook, Power, Standby, Frequency, DirectTx };
int radioCall(RadioCall call);
struct Module { Module(int, int, int, int) {} };
struct ConfigFSK_t { uint32_t frequency; };
struct CC1101 {
  CC1101(Module* module) { delete module; }
  int begin(const ConfigFSK_t&) { return radioCall(RadioCall::Begin); }
  int setOOK(bool) { return radioCall(RadioCall::Ook); }
  int setOutputPower(int) { return radioCall(RadioCall::Power); }
  int standby() { return radioCall(RadioCall::Standby); }
  int setFrequency(uint32_t) { return radioCall(RadioCall::Frequency); }
  int transmitDirectAsync() { return radioCall(RadioCall::DirectTx); }
};
"""

CASES = {
    "init-begin": ("Radio error: -10", "Radio unavailable", "Unknown action."),
    "init-ook": ("Radio error: -11", "Radio unavailable", "Unknown action."),
    "init-power": ("Radio error: -12", "Radio cleanup error: -90", "Radio unavailable"),
    "init-standby": ("Radio error: -13", "Radio unavailable", "Unknown action."),
    "pre-standby": (),
    "pre-frequency": (),
    "pre-direct": (),
    "uncertain-cycle": (),
    "uncertain-ordinary": (),
    "pre-cleanup-fault": (),
    "final-cleanup-fault": (),
    "group": (),
    "group-uncertain": (),
    "lifecycle": (),
    "validation": (),
    "serial": (
        "Radio error: -30",
        "Transmission outcome uncertain; lamp state unknown.",
        "LED strip cycle unknown; use tw, tc, or tn to reset it.",
        "===== WAVORA V2 =====",
        "LED Strip -> Warmer | 0xBE5C04",
        "LED Strip -> Cycle | 0xBE5C07",
        "Radio error: -22",
        "Command waveform not emitted.",
        "Corner Right -> ON | 0x98CA41",
    ),
}

SERIAL_CASES = {
    "serial-lines": (
        "Enter a two-character command.",
        "Unknown action.",
        "Unknown device.",
        "Invalid character in command.",
        "===== WAVORA V2 =====",
        "Corner Right -> Brighter | 0x98CA2F",
        "Corner Right -> OFF | 0x98CA1A",
        "Corner Left -> OFF | 0x9E0C1A",
        "Spiral Lamp -> OFF | 0x08C51A",
        "LED Strip -> OFF | 0xBE5C02",
    ),
    "serial-fragments": ("Corner Left -> ON | 0x9E0C41", "Enter a two-character command."),
    "serial-overflow": (
        "Corner Right -> ON | 0x98CA41",
        "overflow pending LF",
        "Command line too long.",
        "Corner Left -> ON | 0x9E0C41",
    ),
    "serial-faulted": (
        "Radio error: -10",
        "===== WAVORA V2 =====",
        "Radio unavailable; power-cycle controller and radio.",
        "===== WAVORA V2 =====",
        "Radio unavailable; power-cycle controller and radio.",
    ),
}

SERIAL_COUNTS = {
    "serial-lines": {"serial: Enter a two-character command.": 4, "serial: Invalid character in command.": 3,
                     "===== WAVORA V2 =====": 2},
    "serial-fragments": {"serial: Enter a two-character command.": 1},
    "serial-overflow": {"serial: Command line too long.": 1, "serial: Enter a two-character command.": 0},
    "serial-faulted": {"serial: Radio unavailable; power-cycle controller and radio.": 3,
                       "===== WAVORA V2 =====": 2},
    "serial-lighting": {"serial: Enter a two-character command.": 1,
                        "serial: Invalid lighting request.": 13,
                        "serial: Use an individual device key: r, l, s, or t.": 2,
                        "serial: Command line too long.": 1},
    "serial-batch": {"serial: Invalid lighting request.": 9,
                     "serial: Invalid character in command.": 1,
                     "serial: Command line too long.": 1,
                     "serial: No selected devices estimated on.": 1,
                     "serial: Selected target complete (estimated; not acknowledged).": 4},
    "serial-scenes": {"serial: Invalid lighting request.": 6,
                      "serial: Invalid character in command.": 1,
                      "serial: Command line too long.": 1,
                      "serial: Scene Movie complete (estimated; not acknowledged).": 2},
    "serial-temperature": {"serial: Invalid lighting request.": 8,
                           "serial: Invalid character in command.": 1,
                           "serial: Command line too long.": 1,
                           "serial: No selected devices estimated on; preference updated only.": 2,
                           "serial: Temperature request complete (estimated; not acknowledged).": 1},
}

LIGHTING_CASES = {
    "calibration": (),
    "calibration-failures": (),
    "target-execution": (),
    "serial-lighting": (
        "Enter a two-character command.",
        "Corner Right state (not acknowledged)",
        "Power: unknown",
        "Calibration refused: device is not estimated on.",
        "Corner Right -> ON | 0x98CA41",
        "Brightness calibration refused: estimated normal mode is not established.",
        "Calibration complete (estimated; not acknowledged): 13 commands sent.",
        "Target complete (estimated; not acknowledged): 3 commands sent.",
        "Target failed after 0 successful sends; sequence stopped.",
        "Target complete (estimated; not acknowledged): 6 commands sent.",
        "Target refused: estimated level is unknown; calibrate explicitly.",
        "Brightness calibration complete (estimated; not acknowledged): 6 commands sent.",
        "Temperature: estimated 100% (native 6/6)",
        "Corner Right -> OFF | 0x98CA1A",
    ),
}

BATCH_CASES = {
    "batch-targets": (),
    "batch-preflight": (),
    "batch-interrupted": (),
    # MockSerial adds a prefix to every print call, including after a
    # per-device prefix printed without a newline.
    "serial-batch": (
        "No selected devices estimated on.",
        "Corner Right: serial: skipped; power unknown.",
        "Corner Right -> ON | 0x98CA41",
        "Corner Left -> OFF | 0x9E0C1A",
        "Corner Right: serial: already at estimated target; no command sent.",
        "Corner Left: serial: skipped; estimated off.",
        "Corner Right: serial: Target complete (estimated; not acknowledged): 3 commands sent.",
        "Corner Right: serial: Target complete (estimated; not acknowledged): 5 commands sent.",
        "Corner Left: serial: skipped; estimated off.",
        "LED Strip: serial: skipped; power unknown.",
        "Corner Right: serial: already at estimated target; no command sent.",
        "Spiral Lamp: serial: skipped; power unknown.",
        "Selected target refused in preflight; no commands sent.",
        "Corner Right: serial: Target refused: estimated level is unknown; calibrate explicitly.",
        "Selected target interrupted; remaining commands stopped.",
        "Corner Right: serial: Radio error: -30",
        "Transmission outcome uncertain; lamp state unknown.",
        "Target failed after 0 successful sends; sequence stopped.",
        "Corner Right -> ON | 0x98CA41",
        "Corner Left -> ON | 0x9E0C41",
        "Spiral Lamp -> ON | 0x08C541",
        "LED Strip -> ON | 0xBE5C01",
        "Corner Right -> OFF | 0x98CA1A",
        "Corner Left -> OFF | 0x9E0C1A",
        "Spiral Lamp -> OFF | 0x08C51A",
        "LED Strip -> OFF | 0xBE5C02",
    ),
}

SCENE_CASES = {
    "scene-definitions": (),
    "scene-reuse": (),
    "scene-interruption": (),
    "serial-scenes": (
        "Scene Movie complete (estimated; not acknowledged).",
        "Corner Right: serial: Scene target complete (estimated; not acknowledged): 1 commands sent.",
        "LED Strip: serial: Scene target complete (estimated; not acknowledged): 27 commands sent.",
        "Scene Movie complete (estimated; not acknowledged).",
        "Corner Right: serial: skipped; estimated at scene target.",
        "LED Strip: serial: skipped; estimated at scene target.",
        "Scene Cozy interrupted.",
        "Corner Right: serial: Radio error: -30",
        "Transmission outcome uncertain; lamp state unknown.",
        "Scene target failed after 0 successful sends; sequence stopped.",
        "Corner Left: serial: not attempted.",
        "Spiral Lamp: serial: not attempted.",
        "LED Strip: serial: not attempted.",
        "Corner Right state (not acknowledged)",
        "Power: unknown",
    ),
}


TEMPERATURE_CASES = {
    "temperature-levels": (),
    "temperature-selection": (),
    "temperature-preflight": (),
    "temperature-interruption": (),
    "temperature-maximum": (),
    "serial-temperature": (
        "Selected temperature preference: Warm (0%); not a lamp state.",
        "No selected devices estimated on; preference updated only.",
        "Corner Right: serial: skipped; power unknown.",
        "Selected temperature preference: Neutral (50%); not a lamp state.",
        "Scene Movie complete (estimated; not acknowledged).",
        "Brightness: estimated 50% (native 5/10)",
        "Temperature: estimated 50% (native 5/10)",
        "No selected devices estimated on; preference updated only.",
        "Corner Right: serial: skipped; estimated off.",
        "Selected temperature preference: Cool (100%); not a lamp state.",
        "Temperature: estimated 50% (native 5/10)",
        "Temperature request complete (estimated; not acknowledged).",
        "LED Strip: serial: Temperature complete (estimated; not acknowledged): 20 commands sent.",
        "Selected temperature preference: Warm (0%); not a lamp state.",
        "Temperature request interrupted; lamps may differ from preference.",
        "LED Strip: serial: Radio error: -22",
        "Selected temperature preference: Warm (0%); not a lamp state.",
        "LED Strip -> Cooler | 0xBE5C05",
        "Temperature refused in preflight; no commands sent.",
        "LED Strip: serial: Temperature refused: estimated level is unknown; calibrate explicitly.",
        "Selected temperature preference: Warm (0%); not a lamp state.",
        "Selected temperature preference: Warm (0%); not a lamp state.",
    ),
}


def main():
    tests = Path(__file__).resolve().parent
    sketch = tests.parent / "wavora"
    with tempfile.TemporaryDirectory(prefix="wavora-radio-failures-") as directory:
        work = Path(directory)
        for name, source in (
            ("parity_arduino.h", ARDUINO),
            ("Arduino.h", ARDUINO_WITH_GPIO_OBSERVER),
            ("SPI.h", SPI),
            ("RadioLib.h", RADIOLIB),
        ):
            (work / name).write_text(source, encoding="utf-8")

        executable = work / "radio-failures"
        subprocess.run(
            [
                os.environ.get("CXX", "c++"), "-std=c++11", "-Wall", "-Wextra", "-Werror",
                "-I", work, "-I", sketch, "-x", "c++", sketch / "wavora.ino",
                *sorted(sketch.glob("*.cpp")), tests / "radio_failure_cases.cpp",
                "-o", executable,
            ],
            check=True,
        )
        for scenario, messages in (*CASES.items(), *SERIAL_CASES.items(), *LIGHTING_CASES.items(),
                                   *BATCH_CASES.items(), *SCENE_CASES.items(), *TEMPERATURE_CASES.items()):
            run = subprocess.run([executable, scenario], capture_output=True, text=True, timeout=5)
            if run.returncode:
                raise SystemExit(f"{scenario}: exit {run.returncode}\n{run.stdout}\n{run.stderr}")
            if scenario == "lifecycle" and sum(
                line.startswith("spi ") for line in run.stdout.splitlines()
            ) != 1:
                raise SystemExit(f"{scenario}: expected exactly one SPI initialization\n{run.stdout}")
            cursor = 0
            for message in messages:
                cursor = run.stdout.find(message, cursor)
                if cursor < 0:
                    raise SystemExit(f"{scenario}: missing or out-of-order {message!r}\n{run.stdout}")
                cursor += len(message)
            for message, count in SERIAL_COUNTS.get(scenario, {}).items():
                actual = run.stdout.splitlines().count(message)
                if actual != count:
                    raise SystemExit(f"{scenario}: expected {count} lines for {message!r}, saw {actual}")
            print(f"PASS {scenario}")
        print(f"Radio failure checks passed: {len(CASES)} scenarios")
        print(f"Serial input checks passed: {len(SERIAL_CASES)} scenarios")
        print(f"Lighting execution checks passed: {len(LIGHTING_CASES)} scenarios")
        print(f"Selected target checks passed: {len(BATCH_CASES)} scenarios")
        print(f"Fixed scene checks passed: {len(SCENE_CASES)} scenarios")
        print(f"Temperature preference checks passed: {len(TEMPERATURE_CASES)} scenarios")


if __name__ == "__main__":
    main()
