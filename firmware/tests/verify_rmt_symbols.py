#!/usr/bin/env python3
"""Compare production RMT symbols with legacy software-timed RF pulses."""

import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
from verify_legacy_parity import ARDUINO, RADIOLIB, SPI, copy_sketch

CONVERT_RMT = r"""
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
typedef enum { RMT_RX_MODE = 0, RMT_TX_MODE = 1 } rmt_ch_dir_t;
typedef enum { RMT_MEM_NUM_BLOCKS_1 = 1, RMT_MEM_NUM_BLOCKS_2 = 2, RMT_MEM_NUM_BLOCKS_3 = 3 } rmt_reserve_memsize_t;
typedef union {
  struct {
    uint32_t duration0 : 15;
    uint32_t level0 : 1;
    uint32_t duration1 : 15;
    uint32_t level1 : 1;
  };
  uint32_t val;
} rmt_data_t;
inline bool rmtInit(int, rmt_ch_dir_t, rmt_reserve_memsize_t, uint32_t) { return true; }
inline bool rmtSetEOT(int, uint8_t) { return true; }
inline bool rmtWrite(int, rmt_data_t* data, size_t count, uint32_t timeout_ms) {
  if (timeout_ms != 400) return false;
  for (size_t i = 0; i < count; ++i) {
    std::printf("RMT %u %u %u %u\n", data[i].level0, data[i].duration0,
                data[i].level1, data[i].duration1);
  }
  return true;
}
inline bool rmtTransmitCompleted(int) { return true; }
inline bool rmtDeinit(int) { return true; }
"""


def compile_run(work, sources, includes, sanitizer):
    exe = work / "prog"
    cmd = [
        os.environ.get("CXX", "c++"), "-std=c++11", "-Wall", "-Wextra", "-Werror",
        *(["-fsanitize=undefined", "-fno-sanitize-recover=all"] if sanitizer else []),
        "-o", str(exe),
    ]
    for include in includes:
        cmd.extend(["-I", str(include)])
    cmd.extend(str(path) for path in sources)
    subprocess.run(cmd, check=True)
    return subprocess.check_output([exe], text=True).splitlines()


def parse_legacy(lines):
    commands = []
    current = None
    pulses = []
    pending_level = None
    guard = None
    freq = None
    word = None
    for line in lines:
        if line.startswith("BEGIN "):
            current = line
            pulses = []
            pending_level = None
            guard = None
            freq = None
            word = None
            continue
        if current is None:
            continue
        if line.startswith("radio frequency "):
            freq = int(line.split()[-1])
        elif line == "ms 10":
            guard = 10
        elif line.startswith("write 4 "):
            pending_level = int(line.split()[-1])
        elif line.startswith("us "):
            if pending_level is None:
                raise SystemExit(f"duration without level in {current}")
            pulses.append((pending_level, int(line.split()[1])))
            pending_level = None
        elif " | 0x" in line:
            word = line.rsplit("0x", 1)[1]
        elif line == "END":
            commands.append({
                "header": current,
                "word": word,
                "freq": freq,
                "guard": guard,
                "pulses": pulses,
            })
            current = None
    return commands


def parse_symbols(lines, prefix):
    commands = []
    current = None
    symbols = []
    for line in lines:
        if line.startswith("BEGIN "):
            current = line
            symbols = []
            continue
        if current is None:
            continue
        if line.startswith(prefix):
            parts = line.split()
            symbols.append((int(parts[1]), int(parts[2]), int(parts[3]), int(parts[4])))
        elif line == "END":
            commands.append({"header": current, "symbols": symbols})
            current = None
    return commands


def expand(symbols):
    pulses = []
    for level0, duration0, level1, duration1 in symbols:
        if level0 != 1 or level1 != 0:
            raise SystemExit(f"unexpected symbol levels {level0}/{level1}")
        pulses.append((1, duration0))
        pulses.append((0, duration1))
    return pulses


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ubsan", action="store_true")
    args = parser.parse_args()
    tests = Path(__file__).resolve().parent
    firmware = tests.parent
    with tempfile.TemporaryDirectory(prefix="wavora-rmt-symbols-") as directory:
        work = Path(directory)
        sketch = work / "wavora"
        copy_sketch(firmware / "wavora", sketch)
        for name, source in (("Arduino.h", ARDUINO), ("SPI.h", SPI), ("RadioLib.h", RADIOLIB)):
            (work / name).write_text(source, encoding="utf-8")
        (work / "esp32-hal-rmt.h").write_text(CONVERT_RMT, encoding="utf-8")
        driver = work / "legacy_driver.cpp"
        driver.write_text((tests / "legacy_software_trace.cpp").read_text(encoding="utf-8"),
                          encoding="utf-8")

        bounds = compile_run(
            work,
            [tests / "print_rmt_bounds.cpp"],
            [sketch],
            args.ubsan,
        )
        expected_bounds = {
            "resolution_hz=1000000",
            "guard_ms=10",
            "repeats=5",
            "timeout_ms=400",
            "floor_symbols=120",
            "strip_symbols=125",
            "reserved_symbols=192",
            "eof_need=126",
            "max_duration_ticks=32767",
        }
        if not expected_bounds.issubset(set(bounds)):
            raise SystemExit(f"RMT bounds mismatch: {bounds}")
        max_command_us = int(next(line.split("=", 1)[1] for line in bounds if line.startswith("max_command_us=")))
        if max_command_us >= 400000:
            raise SystemExit(f"worst-case command {max_command_us} us exceeds 400 ms timeout")

        legacy_exe = work / "legacy-trace"
        subprocess.run(
            [
                os.environ.get("CXX", "c++"), "-std=c++11", "-Wall", "-Wextra", "-Werror",
                *(["-fsanitize=undefined", "-fno-sanitize-recover=all"] if args.ubsan else []),
                "-I", work, "-x", "c++", firmware / "legacy/RF_CONTROLLER/RF_CONTROLLER.ino",
                driver, "-o", legacy_exe,
            ],
            check=True,
        )
        legacy = parse_legacy(subprocess.check_output([legacy_exe], text=True).splitlines())

        encoded = parse_symbols(
            compile_run(
                work,
                [tests / "rmt_encode_dump.cpp", sketch / "RfPulseEncoder.cpp", sketch / "Devices.cpp"],
                [sketch],
                args.ubsan,
            ),
            "SYM ",
        )
        converted = parse_symbols(
            compile_run(
                work,
                [
                    tests / "rmt_convert_dump.cpp",
                    sketch / "RfTransmitter.cpp",
                    sketch / "RfPulseEncoder.cpp",
                    sketch / "Devices.cpp",
                ],
                [work, sketch],
                args.ubsan,
            ),
            "RMT ",
        )

    if len(legacy) != 34 or len(encoded) != 34 or len(converted) != 34:
        raise SystemExit(
            f"expected 34 commands, got legacy={len(legacy)} encoded={len(encoded)} converted={len(converted)}"
        )

    pulse_total = 0
    symbol_total = 0
    words = set()
    for left, encoder, native in zip(legacy, encoded, converted):
        if encoder["symbols"] != native["symbols"]:
            raise SystemExit(f"native conversion mismatch {encoder['header']} vs {native['header']}")
        parts = encoder["header"].split()
        word = parts[2][2:]
        words.add(word)
        if left["word"] != word:
            raise SystemExit(f"word mismatch legacy={left['word']} rmt={word}")
        if left["freq"] != int(parts[3]):
            raise SystemExit(f"frequency mismatch for {word}")
        if left["guard"] != 10:
            raise SystemExit(f"legacy guard missing for {word}")
        expected_count = 125 if parts[1] == "light-04" else 120
        if int(parts[4]) != expected_count or len(encoder["symbols"]) != expected_count:
            raise SystemExit(f"symbol count {parts[4]} for {word}")
        if "fit=1" not in encoder["header"]:
            raise SystemExit(f"memory fit failed for {word}")
        expanded = expand(native["symbols"])
        if expanded != left["pulses"]:
            for index, (a, b) in enumerate(zip(expanded, left["pulses"])):
                if a != b:
                    raise SystemExit(f"pulse mismatch {word} at {index}: rmt={a} software={b}")
            raise SystemExit(
                f"pulse length mismatch {word}: rmt={len(expanded)} software={len(left['pulses'])}"
            )
        frame = expected_count // 5
        first = native["symbols"][:frame]
        for repeat in range(1, 5):
            if native["symbols"][repeat * frame:(repeat + 1) * frame] != first:
                raise SystemExit(f"repeat {repeat} differs for {word}")
        pulse_total += len(expanded)
        symbol_total += expected_count

    if len(words) != 34:
        raise SystemExit(f"expected all 34 RF words, saw {len(words)}")
    print(
        f"Symbol compare OK: 34 commands, {symbol_total} symbols, "
        f"{pulse_total} pulses, native rmt_data_t conversion matched"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
