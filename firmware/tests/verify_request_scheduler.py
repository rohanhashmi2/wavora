#!/usr/bin/env python3
"""Test the scheduler and real lighting engine with a mocked RF boundary."""

import os
from pathlib import Path
import subprocess
import tempfile


def main():
    tests = Path(__file__).resolve().parent
    sketch = tests.parent / "wavora"
    modules = (
        "Actions", "CommandResolver", "CommandService", "Devices", "LightingExecution",
        "LightingPlanner", "LightingRequests", "LightingState", "RequestScheduler", "Scenes",
    )
    with tempfile.TemporaryDirectory(prefix="wavora-scheduler-") as directory:
        work = Path(directory)
        (work / "Arduino.h").write_text("#pragma once\nvoid delay(unsigned long);\n", encoding="utf-8")
        executable = work / "request-scheduler"
        subprocess.run(
            [
                os.environ.get("CXX", "c++"), "-std=c++11", "-Wall", "-Wextra", "-Werror",
                "-I", work, "-I", sketch, tests / "request_scheduler_cases.cpp",
                *(sketch / f"{module}.cpp" for module in modules), "-o", executable,
            ],
            check=True,
        )
        subprocess.run([executable], check=True, timeout=5)


if __name__ == "__main__":
    main()
