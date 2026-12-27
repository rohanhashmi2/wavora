#!/usr/bin/env python3
"""Exercise persistent device enable flags, storage faults, and the NVS adapter."""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
from verify_legacy_parity import copy_sketch


def compile_and_run(command, executable):
    subprocess.run(command, check=True)
    subprocess.run([executable], check=True, timeout=5)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sanitizer", choices=("undefined",))
    args = parser.parse_args()
    tests = Path(__file__).resolve().parent
    firmware = tests.parent / "wavora"
    nvs = (firmware / "DeviceSettingsNvs.cpp").read_text(encoding="utf-8")
    admin = (firmware / "AdminSerial.cpp").read_text(encoding="utf-8")
    assert 'kNamespace[] = "wavora-devices"' in nvs
    assert 'kKey[] = "flags"' in nvs
    assert "wavora-admin" not in nvs
    assert "SettingsWrite::Ambiguous" in nvs
    assert 'kNamespace[] = "wavora-admin"' in admin
    assert "wavora-devices" not in admin
    modules = (
        "Actions", "CommandResolver", "CommandService", "Devices", "DeviceSettings",
        "LightingExecution", "LightingPlanner", "LightingRequests", "LightingState",
        "RequestScheduler", "Scenes",
    )
    sanitizer = [f"-fsanitize={args.sanitizer}", "-fno-sanitize-recover=all"] if args.sanitizer else []
    compiler = os.environ.get("CXX", "c++")
    with tempfile.TemporaryDirectory(prefix="wavora-device-settings-") as directory:
        work = Path(directory)
        sketch = work / "wavora"
        copy_sketch(firmware, sketch)
        (work / "Arduino.h").write_text("#pragma once\nvoid delay(unsigned long);\n", encoding="utf-8")
        executable = work / "device-settings"
        compile_and_run(
            [
                compiler, "-std=c++11", "-Wall", "-Wextra", "-Werror", *sanitizer,
                "-I", work, "-I", sketch, tests / "device_settings_cases.cpp",
                *(sketch / f"{module}.cpp" for module in modules), "-o", executable,
            ],
            executable,
        )

        adapter = work / "nvs-adapter"
        adapter_dir = work / "nvs-adapter-build"
        adapter_dir.mkdir()
        adapter_sketch = adapter_dir / "wavora"
        copy_sketch(firmware, adapter_sketch)
        (adapter_dir / "Arduino.h").write_text("#pragma once\nvoid delay(unsigned long);\n", encoding="utf-8")
        shutil.copyfile(tests / "nvs_mock.h", adapter_dir / "nvs.h")
        adapter_modules = modules + ("DeviceSettingsNvs",)
        compile_and_run(
            [
                compiler, "-std=c++11", "-Wall", "-Wextra", "-Werror", *sanitizer,
                "-DARDUINO_ARCH_ESP32", "-I", adapter_dir, "-I", adapter_sketch,
                tests / "nvs_adapter_cases.cpp",
                *(adapter_sketch / f"{module}.cpp" for module in adapter_modules),
                "-o", adapter,
            ],
            adapter,
        )


if __name__ == "__main__":
    main()
