#!/usr/bin/env python3
"""Compare controller traces using a host compiler, without Arduino hardware."""

import itertools
import os
from pathlib import Path
import shutil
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
struct MockESP { uint32_t getFreeHeap() const { return 100000; } };
extern MockESP ESP;
extern uint32_t mockMillis;
inline unsigned long millis() { return mockMillis; }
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
#ifdef ASYNC_SKETCH
#include <freertos/FreeRTOS.h>
#endif

MockSerial Serial;
MockSPI SPI;
MockESP ESP;
void setup();
void loop();

void run(const std::string& input) {
  // Keep the historical input as the comparison key. Only the live sketch
  // receives the equivalent numeric device key; the second byte is an action.
  std::printf("input: %s\n", input.c_str());
  std::string command = input;
#ifdef ASYNC_SKETCH
  const auto pos = command.find_first_not_of(" \t\r");
  if (pos != std::string::npos) {
    const auto legacyKey = std::string("rlstRLST").find(command[pos]);
    if (legacyKey != std::string::npos) command[pos] = "1234"[legacyKey % 4];
  }
#endif
  Serial.input = command + '\n';
  loop();
  assert(Serial.input.empty());
#ifdef ASYNC_SKETCH
  mock_rtos::task().pump();
  std::puts("drain:");
  loop();
#endif
}

int main() {
  setup();
#ifdef ASYNC_SKETCH
  mock_rtos::task().pump();
#endif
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


REFERENCE_CONFIG = Path(__file__).resolve().parent / "reference_household_config.h"


def copy_sketch(source, destination):
    """Build only checked-in source shapes, without reading local credentials."""
    destination.mkdir()
    for path in source.iterdir():
        if path.suffix in (".h", ".cpp", ".ino") and path.name != "arduino_secrets.h":
            shutil.copyfile(path, destination / path.name)
    shutil.copyfile(REFERENCE_CONFIG, destination / "HouseholdConfig.h")


def main():
    firmware = Path(__file__).resolve().parents[1]
    legacy = firmware / "legacy/RF_CONTROLLER/RF_CONTROLLER.ino"
    with tempfile.TemporaryDirectory(prefix="wavora-2b-parity-") as directory:
        work = Path(directory)
        modular = work / "wavora/wavora.ino"
        copy_sketch(firmware / "wavora", modular.parent)
        for name, source in (
            ("Arduino.h", ARDUINO), ("SPI.h", SPI), ("RadioLib.h", RADIOLIB),
            ("driver.cpp", DRIVER),
        ):
            (work / name).write_text(source, encoding="utf-8")

        def trace(sketch, modules):
            executable = work / (sketch.stem + "-trace")
            subprocess.run(
                [
                    os.environ.get("CXX", "c++"), "-std=c++11", "-Wall", "-Wextra", "-Werror",
                    "-I", work, "-I", firmware / "tests/freertos-mock",
                    "-I", firmware / "tests/rmt-mock", "-pthread",
                    *(["-DASYNC_SKETCH"] if modules else []),
                    "-x", "c++", sketch, *modules, work / "driver.cpp",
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
        serial_migration = {
            "===== WAVORA V2 =====": "===== WAVORA =====",
            "r = Corner Right": "1 = Corner Right",
            "l = Corner Left": "2 = Corner Left",
            "s = Spiral Lamp": "3 = Spiral Lamp",
            "t = LED Strip": "4 = LED Strip",
            "Examples: r+, lw, s0, t1": "Examples: 11, 10, 2+, 3-, 4w, a0",
        }

        def pulses_from_events(events):
            pulses = []
            pending = None
            for event in events:
                if event.startswith("write 4 "):
                    pending = int(event.split()[-1])
                elif event.startswith("us "):
                    if pending is None:
                        raise SystemExit(f"Pulse duration without a GPIO level: {events}")
                    pulses.append((pending, int(event.split()[1])))
                    pending = None
            return pulses

        def block_traces(lines, legacy):
            # Compare input boundaries, radio/setup events, reconstructed pulse
            # timings, and exact ordered Serial text. RMT GPIO ownership adds
            # pinMode calls that the software-timed legacy path does not emit.
            events, reports, header = [], [], "startup:"
            draining = False
            for line in [*lines, "input: END"]:
                if line.startswith("input: "):
                    if legacy and header != "startup:" and header[7:8].lower() != "a":
                        # The legacy loop sleeps after a valid individual send.
                        # This is separate from the RF guard inside sendCommand.
                        if any(" | 0x" in report for report in reports):
                            if events.pop() != "ms 10":
                                raise AssertionError("Missing legacy post-command Serial delay")
                    radio_events = [event for event in events
                                    if event.startswith(("baud ", "ms ", "radio ", "spi ", "module "))]
                    yield header, radio_events, pulses_from_events(events), reports
                    events, reports, header = [], [], line
                    draining = False
                elif line == "read delimiter 10":
                    continue
                elif line == "drain:":
                    draining = True
                elif draining and line == "ms 10":
                    # The extra host-only empty polling pass drains completions.
                    continue
                elif line.startswith("serial: Request ") and not legacy:
                    continue
                elif not legacy and line in (
                    "serial: enable 1 / disable 1 = Persist lamp availability",
                    "serial: devices = Show enable flags",
                ):
                    continue
                elif line.startswith(("baud ", "ms ", "us ", "write ", "mode ", "radio ", "spi ", "module ")):
                    events.append(line)
                else:
                    if legacy:
                        prefix = "serial: " if line.startswith("serial: ") else ""
                        text = line[len(prefix):]
                        line = prefix + serial_migration.get(text, text)
                    reports.append(line)

        for line, (before, after) in enumerate(itertools.zip_longest(
            block_traces(reference, True), block_traces(actual, False)
        ), 1):
            if before != after:
                raise SystemExit(f"Trace mismatch in block {line}: legacy={before!r}, modular={after!r}")

        if sum(line == "radio tx" for line in actual) != 90:
            raise SystemExit("Unexpected number of mock radio transmissions")
        words = {line.rsplit("0x", 1)[1] for line in actual if line.startswith("serial: ") and " | 0x" in line}
        if len(words) != 34:
            raise SystemExit(f"Expected all 34 RF words, saw {len(words)}")
        print(
            f"Parity OK: {len(actual)} trace lines, 90 mock transmissions, all 34 RF words "
            f"({markers} legacy-only read markers excluded)"
        )

        config = modular.parent / "HouseholdConfig.h"
        original = config.read_text(encoding="utf-8")
        rows = [line for line in original.splitlines() if line.startswith("  {DeviceId::")]
        assert len(rows) == 4
        valid = original.replace("\n".join(rows), "\n".join(reversed(rows)))
        names = ("Corner Right", "Corner Left", "Spiral Lamp", "LED Strip")
        renamed = ("North", "South", "Desk", "Shelf")
        for before, after in zip(names, renamed):
            valid = valid.replace(f'"{before}"', f'"{after}"')
        config.write_text(valid, encoding="utf-8")
        expected = actual[:]
        for i, line in enumerate(expected):
            if line.startswith("serial: "):
                for before, after in zip(names, renamed):
                    line = line.replace(before, after)
                expected[i] = line
        assert trace(modular, sorted(modular.parent.glob("*.cpp"))) == expected
        print("PASS reordered/renamed configuration: exact RF trace and Serial output except configured labels")

        invalid_rows = (
            original.replace(rows[0] + "\n", ""),
            original.replace("DeviceId::Light01", "DeviceId::Light02"),
            original.replace("DeviceId::Light01", "static_cast<DeviceId>(255)"),
        )
        invalid_labels = (
            original.replace('"Corner Right"', '""'),
            original.replace('"Corner Right"', f'"{"x" * 49}"'),
            original.replace('"Living Room"', f'"{"x" * 49}"', 1),
            original.replace('"Corner Right"', '" Edge"'),
            original.replace('"Corner Right"', r'"Embedded\0NUL"'),
            original.replace('"Living Room"', r'"Room\nTwo"', 1),
            original.replace('"Corner Right"', r'"\xc0\xaf"'),
            original.replace('"Corner Right"', r'"\xed\xa0\x80"'),
            original.replace('"Corner Right"', r'"\xf4\x90\x80\x80"'),
            original.replace('"Corner Right"', r'"\xc2\x9f"'),
            original.replace('"Corner Right"', r'"\xe2\x82"'),
        )
        for cases, message in ((invalid_rows, "one row per known device ID"),
                               (invalid_labels, "valid UTF-8 bytes")):
            for content in cases:
                config.write_text(content, encoding="utf-8")
                result = subprocess.run(
                    [os.environ.get("CXX", "c++"), "-std=c++11", "-fsyntax-only", modular.parent / "Devices.cpp"],
                    capture_output=True, text=True, timeout=15,
                )
                assert result.returncode != 0 and message in result.stderr, result.stderr
        print(f"PASS compile-time configuration validation: {len(invalid_rows) + len(invalid_labels)} rejected fixtures")

        live = firmware / "wavora"
        live_compile = subprocess.run(
            [os.environ.get("CXX", "c++"), "-std=c++11", "-fsyntax-only", "-I", live,
             live / "Devices.cpp", live / "Scenes.cpp"],
            capture_output=True, text=True, timeout=15,
        )
        assert live_compile.returncode == 0, live_compile.stderr
        print("PASS live HouseholdConfig.h compiles")

        def lowered_scenes():
            source = work / "scene-dump.cpp"
            source.write_text(
                '#include <cstdio>\n#include "Scenes.h"\n'
                "int main() {\n"
                "  for (const auto& scene : wavora::kScenes) {\n"
                '    std::printf("%u %s %s", static_cast<unsigned>(scene.id), scene.key, scene.name);\n'
                "    for (const auto& target : scene.targets)\n"
                '      std::printf(" %d %d %u", target.included, target.on, target.brightnessPercent);\n'
                '    std::printf("\\n");\n'
                "  }\n"
                "}\n",
                encoding="utf-8",
            )
            executable = work / "scene-dump"
            subprocess.run(
                [os.environ.get("CXX", "c++"), "-std=c++11", "-Wall", "-Wextra", "-Werror",
                 "-I", modular.parent, source, modular.parent / "Scenes.cpp", "-o", executable],
                check=True,
            )
            return subprocess.check_output([executable], text=True)

        config.write_text(original, encoding="utf-8")
        baseline_scenes = lowered_scenes()
        expected_scenes = (
            "0 cozy Cozy 1 1 75 1 1 75 1 1 50 1 0 0\n"
            "1 movie Movie 1 0 0 1 0 0 1 0 0 1 1 50\n"
            "2 gaming Gaming 1 1 75 1 1 75 1 0 0 1 1 75\n"
            "3 hangout Hangout 1 1 100 1 1 100 1 1 50 1 1 50\n"
            "4 late-night Late Night 1 1 30 1 1 30 1 0 0 1 0 0\n"
            "5 ambient Ambient 1 0 0 1 0 0 1 1 30 1 1 30\n"
        )
        assert baseline_scenes == expected_scenes, baseline_scenes
        reordered = original
        for before, after in (
            ("On(DeviceId::Light01, 75), On(DeviceId::Light02, 75), On(DeviceId::Light03, 50), Off(DeviceId::Light04)",
             "Off(DeviceId::Light04), On(DeviceId::Light03, 50), On(DeviceId::Light02, 75), On(DeviceId::Light01, 75)"),
            ("Off(DeviceId::Light01), Off(DeviceId::Light02), Off(DeviceId::Light03), On(DeviceId::Light04, 50)",
             "On(DeviceId::Light04, 50), Off(DeviceId::Light03), Off(DeviceId::Light02), Off(DeviceId::Light01)"),
            ("On(DeviceId::Light01, 75), On(DeviceId::Light02, 75), Off(DeviceId::Light03), On(DeviceId::Light04, 75)",
             "On(DeviceId::Light04, 75), Off(DeviceId::Light03), On(DeviceId::Light02, 75), On(DeviceId::Light01, 75)"),
            ("On(DeviceId::Light01, 100), On(DeviceId::Light02, 100), On(DeviceId::Light03, 50), On(DeviceId::Light04, 50)",
             "On(DeviceId::Light04, 50), On(DeviceId::Light03, 50), On(DeviceId::Light02, 100), On(DeviceId::Light01, 100)"),
            ("On(DeviceId::Light01, 30), On(DeviceId::Light02, 30), Off(DeviceId::Light03), Off(DeviceId::Light04)",
             "Off(DeviceId::Light04), Off(DeviceId::Light03), On(DeviceId::Light02, 30), On(DeviceId::Light01, 30)"),
            ("Off(DeviceId::Light01), Off(DeviceId::Light02), On(DeviceId::Light03, 30), On(DeviceId::Light04, 30)",
             "On(DeviceId::Light04, 30), On(DeviceId::Light03, 30), Off(DeviceId::Light02), Off(DeviceId::Light01)"),
        ):
            reordered = reordered.replace(before, after, 1)
        config.write_text(reordered, encoding="utf-8")
        assert lowered_scenes() == baseline_scenes
        print("PASS reordered scene targets: identical lowered DeviceId order and percentages")

        invalid_scenes = (
            (original.replace("Off(DeviceId::Light04)", "Off(DeviceId::Light01)", 1), "one to four unique On/Off targets"),
            (original.replace("Off(DeviceId::Light04)", "Off(static_cast<DeviceId>(255))", 1), "one to four unique On/Off targets"),
            (original.replace("On(DeviceId::Light01, 75)", "On(DeviceId::Light01, 101)", 1), "one to four unique On/Off targets"),
            (original.replace("On(DeviceId::Light01, 75)", "On(DeviceId::Light01, -1)", 1), "one to four unique On/Off targets"),
            (original.replace("On(DeviceId::Light01, 75)", "On(DeviceId::Light01, 256)", 1), "one to four unique On/Off targets"),
            (original.replace('"Cozy"', '""', 1), "valid names"),
            (original.replace('"Cozy"', f'"{"x" * 49}"', 1), "valid names"),
            (original.replace("SceneId::Movie", "SceneId::Cozy", 1), "unique known IDs"),
            (original.replace("SceneId::Cozy", "static_cast<SceneId>(200)", 1), "unique known IDs"),
            (original.replace('"cozy"', '"evening"', 1), "stable keys"),
            (original.replace('"cozy"', '"cozy\\0bad"', 1), "stable keys"),
            (original.replace('"cozy"', '"cozyX"', 1), "stable keys"),
            (original.replace(
                '  {SceneId::Ambient, "ambient", "Ambient",\n'
                "    Off(DeviceId::Light01), Off(DeviceId::Light02), On(DeviceId::Light03, 30), On(DeviceId::Light04, 30)},\n",
                "",
            ), "six known scenes"),
            (original.replace("On(DeviceId::Light01, 75)", "On(DeviceId::Light01, 2147483647)", 1),
             "one to four unique On/Off targets"),
            (original.replace("On(DeviceId::Light01, 75)", "On(DeviceId::Light01, 4294967295u)", 1),
             "one to four unique On/Off targets"),
            (original.replace("On(DeviceId::Light01, 75)", "On(DeviceId::Light01, 1LL << 40)", 1),
             "one to four unique On/Off targets"),
            (original.replace(
                "On(DeviceId::Light01, 75), On(DeviceId::Light02, 75), On(DeviceId::Light03, 50), Off(DeviceId::Light04)",
                "",
            ), "SceneDefinition"),
            (original.replace(
                "On(DeviceId::Light01, 75), On(DeviceId::Light02, 75), On(DeviceId::Light03, 50), Off(DeviceId::Light04)",
                "On(DeviceId::Light01, 75), On(DeviceId::Light01, 50)",
            ), "one to four unique On/Off targets"),
        )
        for content, message in invalid_scenes:
            config.write_text(content, encoding="utf-8")
            result = subprocess.run(
                [os.environ.get("CXX", "c++"), "-std=c++11", "-fsyntax-only", "-I", modular.parent,
                 modular.parent / "Scenes.cpp"],
                capture_output=True, text=True, timeout=15,
            )
            assert result.returncode != 0 and message in result.stderr, result.stderr
        rejected_types = (
            original.replace("On(DeviceId::Light01, 75)", "On(DeviceId::Light01, 50.9)", 1),
            original.replace("On(DeviceId::Light01, 75)", "On(DeviceId::Light01, true)", 1),
            original.replace("On(DeviceId::Light01, 75)",
                             "household::SceneTarget(DeviceId::Light01, true, 50.9)", 1),
            original.replace("On(DeviceId::Light01, 75)",
                             "household::SceneTarget(DeviceId::Light01, true, true)", 1),
        )
        for content in rejected_types:
            config.write_text(content, encoding="utf-8")
            result = subprocess.run(
                [os.environ.get("CXX", "c++"), "-std=c++11", "-fsyntax-only", "-I", modular.parent,
                 modular.parent / "Scenes.cpp"],
                capture_output=True, text=True, timeout=15,
            )
            assert result.returncode != 0, result.stderr
        print(f"PASS compile-time scene validation: {len(invalid_scenes) + len(rejected_types)} rejected fixtures")

        for brightness in [str(value) for value in range(0, 101)] + ["50u"]:
            config.write_text(original.replace("On(DeviceId::Light01, 75)", f"On(DeviceId::Light01, {brightness})", 1),
                              encoding="utf-8")
            accepted = subprocess.run(
                [os.environ.get("CXX", "c++"), "-std=c++11", "-fsyntax-only", "-I", modular.parent,
                 modular.parent / "Scenes.cpp"],
                capture_output=True, text=True, timeout=15,
            )
            assert accepted.returncode == 0, accepted.stderr
        print("PASS ordinary integer brightness values 0 through 100 remain supported")

        sparse = original.replace(
            "On(DeviceId::Light01, 75), On(DeviceId::Light02, 75), On(DeviceId::Light03, 50), Off(DeviceId::Light04)",
            "On(DeviceId::Light01, 75)",
            1,
        )
        config.write_text(sparse, encoding="utf-8")
        accepted = subprocess.run(
            [os.environ.get("CXX", "c++"), "-std=c++11", "-fsyntax-only", "-I", modular.parent,
             modular.parent / "Scenes.cpp"],
            capture_output=True, text=True, timeout=15,
        )
        assert accepted.returncode == 0, accepted.stderr
        print("PASS one-device sparse scene compiles")


if __name__ == "__main__":
    main()
