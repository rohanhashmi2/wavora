#!/usr/bin/env python3
"""Inject deterministic RadioLib failures into the real Arduino sketch on a host."""

import argparse
import math
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
from verify_legacy_parity import ARDUINO, SPI, copy_sketch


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
    "init-begin": ("Radio error: -10", "Radio unavailable", "Unknown action.",
                   "Corner Right disabled; estimates unknown; no RF sent.", "Device settings: ok.",
                   "Corner Right: disabled", "Enabled: no"),
    "init-ook": ("Radio error: -11", "Radio unavailable", "Unknown action.",
                 "Corner Right disabled; estimates unknown; no RF sent.", "Device settings: ok.",
                 "Corner Right: disabled", "Enabled: no"),
    "init-power": ("Radio error: -12", "Radio cleanup error: -90", "Radio unavailable",
                   "Corner Right disabled; estimates unknown; no RF sent.", "Device settings: ok.",
                   "Corner Right: disabled", "Enabled: no"),
    "init-standby": ("Radio error: -13", "Radio unavailable", "Unknown action.",
                     "Corner Right disabled; estimates unknown; no RF sent.", "Device settings: ok.",
                     "Corner Right: disabled", "Enabled: no"),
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
        "LED strip cycle unknown; use 4w, 4c, or 4n to reset it.",
        "===== WAVORA =====",
        "LED Strip -> Warmer | 0xBE5C04",
        "LED Strip -> Cycle | 0xBE5C07",
        "Radio error: -22",
        "Command waveform not emitted.",
        "Corner Right -> ON | 0x98CA41",
    ),
}

SERIAL_CASES = {
    "serial-numeric-rejections": ("Request 1 accepted.", "Corner Right -> ON | 0x98CA41"),
    "serial-lines": (
        "Enter a two-character command.",
        "Unknown action.",
        "Unknown device.",
        "Invalid character in command.",
        "===== WAVORA =====",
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
        "===== WAVORA =====",
        "Radio error: -10",
        "Radio unavailable; power-cycle controller and radio.",
        "===== WAVORA =====",
        "Radio unavailable; power-cycle controller and radio.",
        "Lighting worker: running; radio initialization failed.",
    ),
    "serial-worker": (
        "Request 1 accepted.",
        "Last published snapshot (through request 0); request 1 in progress.",
        "Enabled: yes",
        "Power: unknown",
        "Last published snapshot (through request 0); request 1 in progress.",
        "Selected temperature preference: Warm",
        "Request 2 accepted.", "Request 3 accepted.", "Request 4 accepted.", "Request 5 accepted.",
        "Request rejected: pending queue full.",
        "Lighting worker: ready.",
        "Active: 1.",
        "Pending: 4/4 (full)serial:  2serial:  3serial:  4serial:  5",
        "Invalid lighting request.",
        "Request 1 completed.", "Corner Right -> ON | 0x98CA41",
        "Request 2 failed.", "Transmission outcome uncertain; lamp state unknown.",
        "Request 3 completed.", "Spiral Lamp -> ON",
        "Request 4 completed.", "LED Strip -> ON",
        "Last published snapshot (through request 4); no active request.", "Power: estimated on",
        "Request 5 completed.", "Corner Right -> OFF",
        "Last published snapshot (through request 5); no active request.", "Power: estimated off",
        "Active: none.", "Pending: 0/4", "Retained results: 0/4.",
        "last sampled worker stack minimum free: 4096 bytes",
    ),
    "serial-result-context": (
        "Request 1 accepted.", "Request 2 accepted.",
        "Request 1 completed.", "Selected temperature preference: Cool",
        "Request 2 completed.", "Selected temperature preference: Neutral",
        "Last published snapshot (through request 2); no active request.",
        "Selected temperature preference: Neutral",
        "Request 3 accepted.", "Request 4 accepted.", "Request 5 accepted.",
        "Request 3 completed.", "Corner Right -> ON",
        "Request 4 completed.", "Calibration complete (estimated; not acknowledged): 13 commands sent.",
        "Request 5 completed.", "Target complete (estimated; not acknowledged): 3 commands sent.",
        "Last published snapshot (through request 5); no active request.",
        "Brightness: estimated 50% (native 3/6)",
    ),
    **{
        case: (
            "Lighting worker: unavailable; worker initialization failed.",
            "Request rejected: lighting worker unavailable.",
            "Active: none.", "Retained results: 0/4.",
            "Enabled: unavailable.", "Power: unknown", "Selected temperature preference: Warm",
        )
        for case in ("serial-task-create-failed", "serial-mutex-create-failed")
    },
}

SERIAL_COUNTS = {
    "serial-lines": {"serial: Enter a two-character command.": 4, "serial: Invalid character in command.": 3,
                     "===== WAVORA =====": 2},
    "serial-fragments": {"serial: Enter a two-character command.": 1},
    "serial-overflow": {"serial: Command line too long.": 1, "serial: Enter a two-character command.": 0},
    "serial-faulted": {"serial: Radio unavailable; power-cycle controller and radio.": 3,
                       "===== WAVORA =====": 2},
    "serial-worker": {
        **{f"serial: Request {i} accepted.": 1 for i in range(1, 6)},
        **{f"serial: Request {i} completed.": 1 for i in (1, 3, 4, 5)},
        "serial: Request 2 failed.": 1, "serial: Request 6 accepted.": 0,
        "serial: Request rejected: pending queue full.": 1,
    },
    "serial-lighting": {"serial: Enter a two-character command.": 1,
                        "serial: Invalid lighting request.": 13,
                        "serial: Use an individual device key: 1, 2, 3, or 4.": 2,
                        "serial: Command line too long.": 1},
    "serial-batch": {"serial: Invalid lighting request.": 9,
                     "serial: Invalid character in command.": 1,
                     "serial: Command line too long.": 1,
                     "serial: No selected devices estimated on.": 1,
                     "serial: Selected target complete (estimated; not acknowledged).": 5},
    "serial-scenes": {"serial: Invalid lighting request.": 6,
                      "serial: Invalid character in command.": 1,
                      "serial: Command line too long.": 1,
                      "serial: Scene Movie complete (estimated; not acknowledged).": 2},
    "serial-temperature": {"serial: Invalid lighting request.": 8,
                           "serial: Invalid character in command.": 1,
                           "serial: Command line too long.": 1,
                           "serial: No selected devices estimated on; preference updated only.": 2,
                           "serial: Temperature request complete (estimated; not acknowledged).": 2},
}

LIGHTING_CASES = {
    "calibration": (),
    "calibration-failures": (),
    "target-execution": (),
    "serial-lighting": (
        "Enter a two-character command.",
        "Corner Right state (not acknowledged)",
        "Enabled: yes",
        "Power: unknown",
        "Calibration refused: device is not estimated on.",
        "Corner Right -> ON | 0x98CA41",
        "Brightness calibration refused: estimated normal mode is not established.",
        "Calibration complete (estimated; not acknowledged): 13 commands sent.",
        "Target complete (estimated; not acknowledged): 3 commands sent.",
        "Target failed after 0 successful sends; sequence stopped.",
        "Target complete (estimated; not acknowledged): 6 commands sent.",
        "Target complete (estimated; not acknowledged): 3 commands sent.",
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
        "Corner Right: serial: already at estimated target; no command sent.",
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
        "LED Strip: serial: Temperature complete (estimated; not acknowledged): 5 commands sent.",
        "Selected temperature preference: Warm (0%); not a lamp state.",
        "Temperature request interrupted; lamps may differ from preference.",
        "LED Strip: serial: Radio error: -22",
        "Selected temperature preference: Warm (0%); not a lamp state.",
        "LED Strip -> Cooler | 0xBE5C05",
        "Temperature request complete (estimated; not acknowledged).",
        "LED Strip: serial: Temperature complete (estimated; not acknowledged): 9 commands sent.",
        "Selected temperature preference: Cool (100%); not a lamp state.",
        "Brightness: estimated 50% (native 5/10)",
        "Temperature: estimated 100% (native 10/10)",
        "Selected temperature preference: Cool (100%); not a lamp state.",
    ),
}


NETWORK_DISABLED = {
    "net-disabled": ("Wi-Fi: disabled", "Wi-Fi retry count: 0.", "Next Wi-Fi retry: not scheduled.",
                     "mDNS: wavora.local — inactive.", "HTTP: disabled.", "Heap free:", "Invalid lighting request.", "Command line too long.",
                     "Corner Right -> ON | 0x98CA41"),
}
WORKER_CASES = {"http-worker-concurrency": ()}
NETWORK_INCOMPLETE = {"net-incomplete": NETWORK_DISABLED["net-disabled"]}
NETWORK_CONFIGURED = {
    "net-connected": (
        "Wi-Fi: starting station.", "Wi-Fi: connecting.", "Request 1 accepted.", "Wi-Fi: connecting.",
        "Lighting worker: ready.", "Active: 1.", "request 1 in progress.", "Enabled: yes", "Power: unknown",
        "Selected temperature preference: Warm", "Request 1 completed.", "Corner Right -> ON | 0x98CA41",
        "Power: estimated on", "Wi-Fi: connected.", "Local IPv4: 192.0.2.10",
        "Signal: -47 dBm", "mDNS: wavora.local — available (registered locally).",
        "Wi-Fi: connected.", "Signal: unavailable.", "Wi-Fi: disconnected.",
        "Next Wi-Fi retry: 2000 ms.", "mDNS: wavora.local — inactive.",
        "Next Wi-Fi retry: 1 ms.", "Wi-Fi: starting station.",
        "Wi-Fi retry count: 1.", "Wi-Fi: connecting.", "Wi-Fi: connected.", "Wi-Fi retry count: 0.",
        "Active: 2.", "Power: estimated on", "Corner Left -> ON | 0x9E0C41",
    ),
    "net-timeout": ("Wi-Fi: starting station.", "Wi-Fi: connecting.", "Wi-Fi: connecting.",
                    "Wi-Fi: connection timed out.", "Next Wi-Fi retry: 2000 ms.",
                    "Corner Right -> ON | 0x98CA41", "Next Wi-Fi retry: 1 ms.",
                    "Wi-Fi: starting station.", "Wi-Fi retry count: 1.", "Wi-Fi: connected.",
                    "Wi-Fi retry count: 0."),
    "net-station-timeout": ("Wi-Fi: starting station.", "Wi-Fi: starting station.",
                            "Wi-Fi: connection timed out.", "Corner Right -> ON | 0x98CA41",
                            "Next Wi-Fi retry: 1 ms.", "Wi-Fi: starting station.", "Wi-Fi: connected."),
    "net-mode-failed": ("Wi-Fi: connection failed.", "Next Wi-Fi retry: 2000 ms.",
                        "Corner Right -> ON | 0x98CA41"),
    "net-connect-failed": ("Wi-Fi: starting station.", "Wi-Fi: connection failed.",
                           "Corner Right -> ON | 0x98CA41"),
    "net-auth-failed": ("Wi-Fi: starting station.", "Wi-Fi: connecting.",
                        "Wi-Fi: connection failed.", "Corner Right -> ON | 0x98CA41"),
    "net-backoff": (*[f"Next Wi-Fi retry: {delay} ms." for delay in
                     (2000, 4000, 8000, 16000, 32000, 60000, 60000)],
                    "Wi-Fi retry count: 7.", "Wi-Fi: connected.", "Wi-Fi retry count: 0.",
                    "Wi-Fi: disconnected.", "Next Wi-Fi retry: 2000 ms.", "Next Wi-Fi retry: 1 ms.",
                    "Wi-Fi: starting station.", "Wi-Fi retry count: 1."),
    "net-shutdown-failed": ("Wi-Fi: connection timed out.",
                            "Wi-Fi station shutdown failed; automatic retries halted.",
                            "Next Wi-Fi retry: not scheduled.", "Corner Right -> ON | 0x98CA41"),
    "mdns-address-change": (
        "Wi-Fi: connected.", "mDNS: wavora.local — inactive.",
        "Local IPv4: 192.0.2.10", "mDNS: wavora.local — available (registered locally).",
        "Local IPv4: 192.0.2.11", "mDNS: wavora.local — available (registered locally).",
        "Wi-Fi: connected.", "mDNS: wavora.local — inactive.",
    ),
    "mdns-retry": (
        "Wi-Fi: connected.", "Local IPv4: 192.0.2.10", "mDNS: wavora.local — failed (retrying while connected).",
        "Local IPv4: 192.0.2.11", "mDNS: wavora.local — failed (retrying while connected).",
        "Corner Right -> ON | 0x98CA41", "Wi-Fi: connected.", "mDNS: wavora.local — available (registered locally).",
    ),
}
TEST_SSID = "wavora-host-test-network"
TEST_PASSWORD = "mock-passphrase-only"


def main():
    cases = dict((*CASES.items(), *SERIAL_CASES.items(), *LIGHTING_CASES.items(),
                  *BATCH_CASES.items(), *SCENE_CASES.items(), *TEMPERATURE_CASES.items(),
                  *NETWORK_DISABLED.items(), *WORKER_CASES.items()))
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--case", action="append", choices=[*cases, *NETWORK_CONFIGURED, *NETWORK_INCOMPLETE],
                        help="run only this scenario (repeatable)")
    network = parser.add_mutually_exclusive_group()
    network.add_argument("--mock-wifi", action="store_true", help="run configured network cases with mock credentials")
    network.add_argument("--mock-wifi-incomplete", choices=("ssid", "password", "missing-ssid", "missing-password"),
                         help="test a mock configuration with an empty value or missing definition")
    parser.add_argument("--sanitizer", choices=("address", "undefined", "address,undefined"))
    parser.add_argument("--timeout", type=float, default=5, help="per-scenario timeout in seconds (default: 5)")
    parser.add_argument("--verbose", action="store_true", help="print scenario progress and captured diagnostics")
    args = parser.parse_args()
    if not math.isfinite(args.timeout) or args.timeout <= 0:
        parser.error("--timeout must be positive and finite")
    if args.mock_wifi:
        cases = NETWORK_CONFIGURED
    elif args.mock_wifi_incomplete:
        cases = NETWORK_INCOMPLETE
    if args.case and any(case not in cases for case in args.case):
        parser.error("selected cases do not match the requested Wi-Fi build")
    mock_wifi = args.mock_wifi or args.mock_wifi_incomplete

    tests = Path(__file__).resolve().parent
    with tempfile.TemporaryDirectory(prefix="wavora-radio-failures-") as directory:
        work = Path(directory)
        sketch = work / "wavora"
        copy_sketch(tests.parent / "wavora", sketch)
        if mock_wifi:
            ssid = "" if args.mock_wifi_incomplete == "ssid" else TEST_SSID
            password = "" if args.mock_wifi_incomplete == "password" else TEST_PASSWORD
            config = "" if args.mock_wifi_incomplete == "missing-ssid" else f'#define SECRET_SSID "{ssid}"\n'
            if args.mock_wifi_incomplete != "missing-password":
                config += f'#define SECRET_PASS "{password}"\n'
            (sketch / "arduino_secrets.h").write_text(config, encoding="utf-8")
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
                *([f"-fsanitize={args.sanitizer}", "-fno-sanitize-recover=all"] if args.sanitizer else []),
                "-I", work, "-I", sketch, "-I", tests / "freertos-mock",
                "-I", tests / "rmt-mock", "-pthread",
                *(["-DWAVORA_TEST_WIFI", "-I", tests / "wifi-mock"] if mock_wifi else []),
                *(["-DWAVORA_TEST_WIFI_INCOMPLETE"] if args.mock_wifi_incomplete else []),
                "-x", "c++", sketch / "wavora.ino",
                *sorted(sketch.glob("*.cpp")), tests / "radio_failure_cases.cpp",
                "-o", executable,
            ],
            check=True,
        )
        failed = False
        for scenario in args.case or cases:
            if args.verbose:
                print(f"RUN {scenario}", flush=True)
            try:
                run = subprocess.run([executable, scenario], capture_output=True, text=True, timeout=args.timeout)
            except subprocess.TimeoutExpired as error:
                print(f"TIMEOUT {scenario} after {args.timeout:g}s", file=sys.stderr)
                for stream in ("stdout", "stderr"):
                    output = (getattr(error, stream) or b"").decode(errors="replace")
                    print(f"{stream}: {output or '(empty)'}", file=sys.stderr)
                failed = True
                continue
            messages = cases[scenario]
            if args.verbose and run.stderr:
                print(run.stderr, file=sys.stderr, end="")
            if run.returncode:
                raise SystemExit(f"{scenario}: exit {run.returncode}\n{run.stdout}\n{run.stderr}")
            if mock_wifi and any(secret in run.stdout or secret in run.stderr
                                 for secret in (TEST_SSID, TEST_PASSWORD)):
                raise SystemExit(f"{scenario}: network credentials appeared in output")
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
            print(f"PASS {scenario}", flush=True)
        if failed:
            raise SystemExit(1)
        if args.case:
            print(f"Selected checks passed: {len(args.case)} scenarios")
            return
        if args.mock_wifi:
            print(f"Configured Wi-Fi checks passed: {len(cases)} scenarios")
            return
        if args.mock_wifi_incomplete:
            print(f"Incomplete Wi-Fi check passed ({args.mock_wifi_incomplete})")
            return
        print(f"Radio failure checks passed: {len(CASES)} scenarios")
        print(f"Serial input checks passed: {len(SERIAL_CASES)} scenarios")
        print(f"Lighting execution checks passed: {len(LIGHTING_CASES)} scenarios")
        print(f"Selected target checks passed: {len(BATCH_CASES)} scenarios")
        print(f"Fixed scene checks passed: {len(SCENE_CASES)} scenarios")
        print(f"Temperature preference checks passed: {len(TEMPERATURE_CASES)} scenarios")
        print(f"Unconfigured Wi-Fi checks passed: {len(NETWORK_DISABLED)} scenario")
        print(f"HTTP-origin worker concurrency checks passed: {len(WORKER_CASES)} scenario")


if __name__ == "__main__":
    main()
