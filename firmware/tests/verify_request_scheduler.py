#!/usr/bin/env python3
"""Test the scheduler and real lighting engine with a mocked RF boundary."""

import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
from verify_legacy_parity import copy_sketch


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sanitizer", choices=("undefined",))
    args = parser.parse_args()
    tests = Path(__file__).resolve().parent
    modules = (
        "Actions", "CommandResolver", "CommandService", "Devices", "LightingExecution",
        "LightingPlanner", "LightingRequests", "LightingState", "RequestScheduler", "Scenes",
        "DeviceSettings",
    )
    with tempfile.TemporaryDirectory(prefix="wavora-scheduler-") as directory:
        work = Path(directory)
        sketch = work / "wavora"
        copy_sketch(tests.parent / "wavora", sketch)
        (work / "Arduino.h").write_text("#pragma once\nvoid delay(unsigned long);\n", encoding="utf-8")
        executable = work / "request-scheduler"
        subprocess.run(
            [
                os.environ.get("CXX", "c++"), "-std=c++11", "-Wall", "-Wextra", "-Werror",
                *([f"-fsanitize={args.sanitizer}", "-fno-sanitize-recover=all"] if args.sanitizer else []),
                "-I", work, "-I", sketch, tests / "request_scheduler_cases.cpp",
                *(sketch / f"{module}.cpp" for module in modules), "-o", executable,
            ],
            check=True,
        )
        subprocess.run([executable], check=True, timeout=5)


if __name__ == "__main__":
    main()
