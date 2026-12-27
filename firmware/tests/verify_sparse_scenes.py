#!/usr/bin/env python3
"""Exercise isolated sparse-scene fixtures without changing production scenes."""

import os
from pathlib import Path
import shutil
import subprocess
import tempfile


MODULES = (
    "Actions", "CommandResolver", "CommandService", "Devices", "LightingExecution",
    "LightingPlanner", "LightingState", "Scenes", "DeviceSettings",
)


def compile_scenes(sketch, extra=()):
    return subprocess.run(
        [os.environ.get("CXX", "c++"), "-std=c++11", "-fsyntax-only", "-I", sketch,
         sketch / "Scenes.cpp", *extra],
        capture_output=True, text=True, timeout=15,
    )


def main():
    tests = Path(__file__).resolve().parent
    firmware = tests.parent / "wavora"
    with tempfile.TemporaryDirectory(prefix="wavora-sparse-scenes-") as directory:
        work = Path(directory)
        sketch = work / "wavora"
        sketch.mkdir()
        for path in firmware.iterdir():
            if path.suffix in (".h", ".cpp", ".ino") and path.name != "arduino_secrets.h":
                shutil.copyfile(path, sketch / path.name)
        shutil.copyfile(tests / "sparse_household_config.h", sketch / "HouseholdConfig.h")
        (work / "Arduino.h").write_text("#pragma once\nvoid delay(unsigned long);\n", encoding="utf-8")

        live = compile_scenes(firmware)
        assert live.returncode == 0, live.stderr
        print("PASS live HouseholdConfig.h compiles independently")

        sparse = compile_scenes(sketch)
        assert sparse.returncode == 0, sparse.stderr
        print("PASS isolated sparse HouseholdConfig compiles")

        original = (sketch / "HouseholdConfig.h").read_text(encoding="utf-8")
        invalid = (
            original.replace("    On(DeviceId::Light01, 75)},", "    },", 1),
            original.replace("On(DeviceId::Light01, 75)", "On(DeviceId::Light01, 75), On(DeviceId::Light01, 50)", 1),
            original.replace("On(DeviceId::Light01, 75)", "On(static_cast<DeviceId>(255), 75)", 1),
            original.replace("On(DeviceId::Light01, 75)", "On(DeviceId::Light01, 101)", 1),
            original.replace("On(DeviceId::Light01, 75)", "On(DeviceId::Light01, true)", 1),
            original.replace("On(DeviceId::Light01, 75)", "On(DeviceId::Light01, 50.9)", 1),
        )
        for content in invalid:
            (sketch / "HouseholdConfig.h").write_text(content, encoding="utf-8")
            rejected = compile_scenes(sketch)
            assert rejected.returncode != 0, rejected.stderr
        (sketch / "HouseholdConfig.h").write_text(original, encoding="utf-8")
        print(f"PASS sparse compile-time validation: {len(invalid)} rejected fixtures")

        executable = work / "sparse-scenes"
        subprocess.run(
            [
                os.environ.get("CXX", "c++"), "-std=c++11", "-Wall", "-Wextra", "-Werror",
                "-I", work, "-I", sketch, tests / "sparse_scene_cases.cpp",
                *(sketch / f"{module}.cpp" for module in MODULES), "-o", executable,
            ],
            check=True,
        )
        output = subprocess.check_output([executable], text=True, timeout=5)
        print(output, end="")


if __name__ == "__main__":
    main()
