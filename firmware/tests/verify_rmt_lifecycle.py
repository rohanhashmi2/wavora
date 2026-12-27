#!/usr/bin/env python3
"""Host-check production RMT GPIO ownership, timeout, abort, and latched faults."""

import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
from verify_legacy_parity import copy_sketch

ARDUINO = r"""
#pragma once
#include <cstdint>
constexpr int LOW = 0, HIGH = 1, INPUT = 0, OUTPUT = 1;
void pinMode(int pin, int mode);
void digitalWrite(int pin, int value);
void delay(unsigned long ms);
void delayMicroseconds(unsigned int us);
"""

SPI = r"""
#pragma once
struct MockSPI { void begin(int, int, int, int); };
extern MockSPI SPI;
"""

RADIOLIB = r"""
#pragma once
#include <cstdint>
constexpr int RADIOLIB_NC = -1, RADIOLIB_ERR_NONE = 0;
struct Module { Module(int, int, int, int) {} };
struct ConfigFSK_t { uint32_t frequency; };
struct CC1101 {
  CC1101(Module* module) { delete module; }
  int begin(const ConfigFSK_t&);
  int setOOK(bool);
  int setOutputPower(int);
  int standby();
  int setFrequency(uint32_t);
  int transmitDirectAsync();
};
"""

RMT_HAL = r"""
#pragma once
#include <stddef.h>
#include <stdint.h>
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
bool rmtInit(int pin, rmt_ch_dir_t channel_direction, rmt_reserve_memsize_t memsize, uint32_t frequency_Hz);
bool rmtSetEOT(int pin, uint8_t EOT_Level);
bool rmtWrite(int pin, rmt_data_t* data, size_t num_rmt_symbols, uint32_t timeout_ms);
bool rmtTransmitCompleted(int pin);
bool rmtDeinit(int pin);
"""

STUBS = r"""
#include "Arduino.h"
#include "SPI.h"
#include "RadioLib.h"
#include "esp32-hal-rmt.h"
#include <cstdio>

int g_fail = 0;
static int g_standby_calls = 0;
static bool g_tx_done = true;
static bool g_attached = false;

MockSPI SPI;
void MockSPI::begin(int, int, int, int) { std::puts("spi"); }
void pinMode(int pin, int mode) { std::printf("mode %d %d\n", pin, mode); }
void digitalWrite(int pin, int value) { std::printf("write %d %d\n", pin, value); }
void delay(unsigned long ms) { std::printf("ms %lu\n", ms); }
void delayMicroseconds(unsigned int us) { std::printf("us %u\n", us); }
int CC1101::begin(const ConfigFSK_t&) { std::puts("radio begin"); return 0; }
int CC1101::setOOK(bool) { std::puts("radio ook"); return 0; }
int CC1101::setOutputPower(int) { std::puts("radio power"); return 0; }
int CC1101::standby() {
  ++g_standby_calls;
  std::printf("radio standby %d\n", g_standby_calls);
  if (g_fail == 6 && g_standby_calls >= 3) return -22;
  return 0;
}
int CC1101::setFrequency(uint32_t hz) {
  std::printf("radio freq %lu\n", static_cast<unsigned long>(hz));
  return 0;
}
int CC1101::transmitDirectAsync() { std::puts("radio tx"); return 0; }

bool rmtInit(int pin, rmt_ch_dir_t dir, rmt_reserve_memsize_t mem, uint32_t hz) {
  std::printf("rmtInit pin=%d dir=%d mem=%d hz=%lu\n", pin, dir, mem, static_cast<unsigned long>(hz));
  if (g_fail == 1) {
    std::puts("rmtInit failed; pin ownership unresolved");
    return false;
  }
  g_attached = true;
  return true;
}
bool rmtSetEOT(int pin, uint8_t level) {
  std::printf("rmtSetEOT pin=%d level=%u\n", pin, level);
  return g_fail != 2 && g_fail != 7;
}
bool rmtWrite(int pin, rmt_data_t* data, size_t count, uint32_t timeout_ms) {
  std::printf("rmtWrite pin=%d count=%zu timeout=%lu first=%u/%u last=%u/%u\n",
              pin, count, static_cast<unsigned long>(timeout_ms),
              data[0].duration0, data[0].duration1,
              data[count - 1].duration0, data[count - 1].duration1);
  if (timeout_ms == 0 || timeout_ms == 0xFFFFFFFFu) {
    std::puts("bad timeout");
    return false;
  }
  if (g_fail == 3 || g_fail == 8) { g_tx_done = false; return false; }
  if (g_fail == 4) { g_tx_done = true; return false; }
  g_tx_done = true;
  return true;
}
bool rmtTransmitCompleted(int pin) {
  std::printf("rmtTransmitCompleted pin=%d done=%d\n", pin, g_tx_done ? 1 : 0);
  return g_tx_done;
}
bool rmtDeinit(int pin) {
  std::printf("rmtDeinit pin=%d attached=%d\n", pin, g_attached ? 1 : 0);
  if (g_fail == 5 || g_fail == 7 || g_fail == 8) {
    std::puts("rmtDeinit failed; pin ownership unresolved");
    return false;
  }
  g_attached = false;
  return true;
}
"""


def compile_exe(work, sketch, sanitizer):
    exe = work / "lifecycle"
    cmd = [
        os.environ.get("CXX", "c++"), "-std=c++11", "-Wall", "-Wextra", "-Werror",
        *(["-fsanitize=undefined", "-fno-sanitize-recover=all"] if sanitizer else []),
        "-I", str(work), "-I", str(sketch),
        str(Path(__file__).resolve().parent / "rmt_lifecycle.cpp"),
        str(sketch / "RfTransmitter.cpp"),
        str(sketch / "RfPulseEncoder.cpp"),
        str(sketch / "Devices.cpp"),
        str(work / "stubs.cpp"),
        "-o", str(exe),
    ]
    subprocess.run(cmd, check=True)
    return exe


def run_case(exe, name):
    return subprocess.check_output([exe, name], text=True).splitlines()


def require(lines, expected):
    text = "\n".join(lines)
    for item in expected:
        if item not in text:
            raise SystemExit(f"missing {item!r} in:\n{text}")


def forbid(lines, unexpected):
    text = "\n".join(lines)
    for item in unexpected:
        if item in text:
            raise SystemExit(f"unexpected {item!r} in:\n{text}")


RF_ACTIVITY = (
    "radio tx",
    "radio freq",
    "radio standby",
    "radio begin",
    "radio ook",
    "radio power",
    "rmtInit",
    "rmtSetEOT",
    "rmtWrite",
    "rmtTransmitCompleted",
    "rmtDeinit",
    "ms 10",
)


def case_lines(lines, case_name):
    start = lines.index(f"CASE {case_name}")
    end = lines.index("ENDCASE", start)
    return lines[start:end + 1]


def forbid_gpio_after(lines, case_name, marker, message):
    after = case_lines(lines, case_name)
    marker_at = after.index(marker)
    if any(line.startswith("mode 4 ") or line.startswith("write 4 ")
           for line in after[marker_at + 1:]):
        raise SystemExit(f"{message}: {after}")


def forbid_followup_activity(lines, case_name, tx_line, check_gpio):
    after = case_lines(lines, case_name)
    tx_at = after.index(tx_line)
    follow = after[tx_at + 1:]
    if not any(line.startswith("SECOND ") for line in follow):
        raise SystemExit(f"missing SECOND attempt after {tx_line!r}: {after}")
    if not any(line.startswith("BEGIN2 ") for line in follow):
        raise SystemExit(f"missing BEGIN2 attempt after {tx_line!r}: {after}")
    if any(token in line for line in follow for token in RF_ACTIVITY):
        raise SystemExit(f"RF activity after latched {case_name} failure: {after}")
    if check_gpio and any(line.startswith("mode 4 ") or line.startswith("write 4 ")
                          for line in follow):
        raise SystemExit(f"GPIO operation after latched {case_name} failure: {after}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ubsan", action="store_true")
    args = parser.parse_args()
    tests = Path(__file__).resolve().parent
    with tempfile.TemporaryDirectory(prefix="wavora-rmt-life-") as directory:
        work = Path(directory)
        sketch = work / "wavora"
        copy_sketch(tests.parent / "wavora", sketch)
        (work / "Arduino.h").write_text(ARDUINO, encoding="utf-8")
        (work / "SPI.h").write_text(SPI, encoding="utf-8")
        (work / "RadioLib.h").write_text(RADIOLIB, encoding="utf-8")
        (work / "esp32-hal-rmt.h").write_text(RMT_HAL, encoding="utf-8")
        (work / "stubs.cpp").write_text(STUBS, encoding="utf-8")
        exe = compile_exe(work, sketch, args.ubsan)

        success = run_case(exe, "success")
        require(success, [
            "TX Sent 0 cleanup=0 available=1",
            "ms 10",
            "rmtInit pin=4 dir=1 mem=3 hz=1000000",
            "rmtSetEOT pin=4 level=0",
            "rmtWrite pin=4 count=120 timeout=400",
            "rmtDeinit pin=4 attached=1",
            "write 4 0",
            "mode 4 0",
        ])
        guard_at = success.index("ms 10")
        init_at = success.index("rmtInit pin=4 dir=1 mem=3 hz=1000000")
        deinit_at = success.index("rmtDeinit pin=4 attached=1")
        input_at = max(i for i, line in enumerate(success) if line == "mode 4 0")
        if not (guard_at < init_at < deinit_at < input_at):
            raise SystemExit(f"GPIO/RMT order wrong: {success}")
        forbid(success, ["us ", "bad timeout"])

        init_fail = run_case(exe, "init")
        require(init_fail, [
            "TX Uncertain -2101 cleanup=-2101 available=0",
            "rmtInit failed; pin ownership unresolved",
            "radio standby",
            "SECOND Unavailable",
            "BEGIN2 Unavailable",
        ])
        forbid(init_fail, [
            "rmtWrite", "TX Sent", "SECOND Sent",
            "TX Uncertain -2101 cleanup=0 available=1",
        ])
        forbid_gpio_after(
            init_fail, "init", "rmtInit failed; pin ownership unresolved",
            "GPIO operation after failed rmtInit",
        )
        forbid_followup_activity(
            init_fail, "init",
            "TX Uncertain -2101 cleanup=-2101 available=0",
            True,
        )

        eot_fail = run_case(exe, "eot")
        require(eot_fail, ["TX Uncertain -2101", "rmtDeinit", "mode 4 0"])
        forbid(eot_fail, ["rmtWrite", "TX Sent"])
        eot_deinit = eot_fail.index("rmtDeinit pin=4 attached=1")
        eot_input = max(i for i, line in enumerate(eot_fail) if line == "mode 4 0")
        if eot_deinit > eot_input:
            raise SystemExit(f"EOT abort restored GPIO before deinit: {eot_fail}")

        timeout = run_case(exe, "timeout")
        require(timeout, ["TX Uncertain -2104", "rmtTransmitCompleted pin=4 done=0", "rmtDeinit"])
        forbid(timeout, ["TX Sent"])

        write_fail = run_case(exe, "write")
        require(write_fail, ["TX Uncertain -2103", "rmtDeinit"])
        forbid(write_fail, ["TX Sent"])

        deinit_fail = run_case(exe, "deinit")
        require(deinit_fail, [
            "TX Uncertain -2105 cleanup=-2105 available=0",
            "rmtDeinit pin=4 attached=1",
            "rmtDeinit failed; pin ownership unresolved",
            "radio standby",
            "SECOND Unavailable",
            "BEGIN2 Unavailable",
        ])
        forbid(deinit_fail, ["TX Sent", "SECOND Sent", "TX Uncertain -2105 cleanup=0 available=1"])
        forbid_gpio_after(
            deinit_fail, "deinit", "rmtDeinit failed; pin ownership unresolved",
            "GPIO operation after failed RMT deinit",
        )
        forbid_followup_activity(
            deinit_fail, "deinit",
            "TX Uncertain -2105 cleanup=-2105 available=0",
            True,
        )

        def require_latched_abort(lines, case_name, tx_line):
            require(lines, [
                tx_line,
                "rmtDeinit pin=4 attached=1",
                "rmtDeinit failed; pin ownership unresolved",
                "SECOND Unavailable",
                "BEGIN2 Unavailable",
            ])
            forbid_gpio_after(
                lines, case_name, "rmtDeinit failed; pin ownership unresolved",
                "GPIO operation after abortUncertain deinit failure",
            )
            forbid_followup_activity(lines, case_name, tx_line, True)

        require_latched_abort(
            run_case(exe, "eot-deinit"),
            "eot-deinit",
            "TX Uncertain -2101 cleanup=-2105 available=0",
        )
        require_latched_abort(
            run_case(exe, "timeout-deinit"),
            "timeout-deinit",
            "TX Uncertain -2104 cleanup=-2105 available=0",
        )

        standby_fail = run_case(exe, "standby-final")
        require(standby_fail, [
            "TX Uncertain -22 cleanup=-22 available=0",
            "rmtDeinit",
            "SECOND Unavailable",
            "BEGIN2 Unavailable",
        ])
        after = standby_fail[standby_fail.index("CASE standby-final"):]
        deinit_index = after.index("rmtDeinit pin=4 attached=1")
        if "mode 4 0" in after[deinit_index:]:
            raise SystemExit(f"INPUT restored after cleanup fault: {after}")
        if "write 4 0" not in after[deinit_index:]:
            raise SystemExit(f"GDO0 was not held LOW after cleanup fault: {after}")
        forbid_followup_activity(
            standby_fail, "standby-final",
            "TX Uncertain -22 cleanup=-22 available=0",
            False,
        )

    print("RMT lifecycle OK: init/deinit ownership latch, abortUncertain release, no-RF follow-up")
    return 0


if __name__ == "__main__":
    sys.exit(main())
