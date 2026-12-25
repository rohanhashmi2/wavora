#!/usr/bin/env python3
"""Compare controller traces using a host compiler, without Arduino hardware."""

import itertools
import os
from pathlib import Path
import subprocess
import tempfile


ARDUINO = r"""
#pragma once
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <string>

constexpr int LOW = 0, HIGH = 1, INPUT = 0, OUTPUT = 1;
inline void pinMode(int pin, int mode) { std::printf("mode %d %d\n", pin, mode); }
inline void digitalWrite(int pin, int value) { std::printf("write %d %d\n", pin, value); }
inline void delay(unsigned long ms) { std::printf("ms %lu\n", ms); }
inline void delayMicroseconds(unsigned int us) { std::printf("us %u\n", us); }

struct String {
  std::string text;
  void trim() {
    const auto first = text.find_first_not_of(" \t\r\n\v\f");
    text = first == std::string::npos
      ? "" : text.substr(first, text.find_last_not_of(" \t\r\n\v\f") - first + 1);
  }
  void toLowerCase() {
    for (char& ch : text) {
      ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
  }
  bool operator==(const char* rhs) const { return text == rhs; }
  std::size_t length() const { return text.size(); }
  char operator[](std::size_t i) const { return text[i]; }
};

struct MockSerial {
  std::string input;
  void begin(int baud) { std::printf("baud %d\n", baud); }
  bool available() const { return !input.empty(); }
  int read() {
    if (input.empty()) return -1;
    const unsigned char byte = input.front();
    input.erase(0, 1);
    return byte;
  }
  String readStringUntil(char delimiter) {
    const auto end = input.find(delimiter);
    String line{input.substr(0, end)};
    input.erase(0, end == std::string::npos ? input.size() : end + 1);
    std::printf("read delimiter %d\n", delimiter);
    return line;
  }
  void println(const char* line) { std::printf("serial: %s\n", line); }
  template <typename... Args>
  void printf(const char* format, Args... args) {
    std::fputs("serial: ", stdout);
    std::printf(format, args...);
  }
};
extern MockSerial Serial;
"""

SPI = r"""
#pragma once
#include "Arduino.h"
struct MockSPI {
  void begin(int sck, int miso, int mosi, int cs) {
    std::printf("spi %d %d %d %d\n", sck, miso, mosi, cs);
  }
};
extern MockSPI SPI;
"""

RADIOLIB = r"""
#pragma once
#include "Arduino.h"
constexpr int RADIOLIB_NC = -1, RADIOLIB_ERR_NONE = 0;
struct Module {
  Module(int cs, int irq, int reset, int gpio) {
    std::printf("module %d %d %d %d\n", cs, irq, reset, gpio);
  }
};
struct ConfigFSK_t { uint32_t frequency; };
struct CC1101 {
  CC1101(Module* module) { delete module; }
  int begin(const ConfigFSK_t& cfg) {
    std::printf("radio begin %lu\n", static_cast<unsigned long>(cfg.frequency));
    return 0;
  }
  int standby() { std::puts("radio standby"); return 0; }
  int setOOK(bool enable) { std::printf("radio ook %d\n", enable); return 0; }
  int setOutputPower(int dbm) { std::printf("radio power %d\n", dbm); return 0; }
  int setFrequency(uint32_t hz) {
    std::printf("radio frequency %lu\n", static_cast<unsigned long>(hz));
    return 0;
  }
  int transmitDirectAsync() { std::puts("radio tx"); return 0; }
};
"""

DRIVER = r"""
#include <cassert>
#include "SPI.h"

MockSerial Serial;
MockSPI SPI;
void setup();
void loop();

void run(const std::string& input) {
  std::printf("input: %s\n", input.c_str());
  Serial.input = input + '\n';
  loop();
  assert(Serial.input.empty());
}

int main() {
  setup();
  loop();
  for (const char* input : {" M ", "", "r", "r11", "rz", "x1", "xz", " R+ \r"}) {
    run(input);
  }
  for (char device : std::string("rlst")) {
    for (char action : std::string("10+-wctn")) {
      run(std::string{device, action});
    }
  }
  // Four cycles from reset; each reset action is exercised from a nonzero index.
  for (const char* input : {"tt", "tt", "tt", "tt", "tw", "tt", "tc", "tt", "tn", "tt",
                            "t0", "t1", "t+", "t-", "rt", "tt", "at", "at", "at", "an",
                            "tt", "a1", "a0", "a+", "a-", "aw", "ac"}) {
    run(input);
  }
}
"""


def main():
    firmware = Path(__file__).resolve().parents[1]
    legacy = firmware / "legacy/RF_CONTROLLER/RF_CONTROLLER.ino"
    modular = firmware / "wavora/wavora.ino"
    with tempfile.TemporaryDirectory(prefix="wavora-2b-parity-") as directory:
        work = Path(directory)
        for name, source in (
            ("Arduino.h", ARDUINO), ("SPI.h", SPI), ("RadioLib.h", RADIOLIB),
            ("driver.cpp", DRIVER),
        ):
            (work / name).write_text(source, encoding="utf-8")

        def trace(sketch, modules):
            executable = work / sketch.stem
            subprocess.run(
                [
                    os.environ.get("CXX", "c++"), "-std=c++11", "-Wall", "-Wextra", "-Werror",
                    "-I", work, "-x", "c++", sketch, *modules, work / "driver.cpp",
                    "-o", executable,
                ],
                check=True,
            )
            return subprocess.check_output([executable], text=True).splitlines()

        reference = trace(legacy, [])
        actual = trace(modular, sorted(modular.parent.glob("*.cpp")))
        # Only the legacy Stream API emits this mock-only call marker.
        markers = reference.count("read delimiter 10")
        if markers != sum(line.startswith("input: ") for line in reference):
            raise SystemExit("Expected one legacy readStringUntil marker per input line")
        reference = [line for line in reference if line != "read delimiter 10"]
        for line, (before, after) in enumerate(itertools.zip_longest(reference, actual), 1):
            if before != after:
                raise SystemExit(f"Trace mismatch at line {line}: legacy={before!r}, modular={after!r}")

        if sum(line == "radio tx" for line in actual) != 90:
            raise SystemExit("Unexpected number of mock radio transmissions")
        words = {line.rsplit("0x", 1)[1] for line in actual if line.startswith("serial: ") and " | 0x" in line}
        if len(words) != 34:
            raise SystemExit(f"Expected all 34 RF words, saw {len(words)}")
        print(
            f"Parity OK: {len(actual)} trace lines, 90 mock transmissions, all 34 RF words "
            f"({markers} legacy-only read markers excluded)"
        )


if __name__ == "__main__":
    main()
