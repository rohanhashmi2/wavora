#!/usr/bin/env python3
"""Compile and test normalized lighting plans without hardware stubs."""

import os
from pathlib import Path
import subprocess
import tempfile


def main():
    tests = Path(__file__).resolve().parent
    sketch = tests.parent / "wavora"
    with tempfile.TemporaryDirectory(prefix="wavora-lighting-planner-") as directory:
        executable = Path(directory) / "lighting-planner"
        subprocess.run(
            [
                os.environ.get("CXX", "c++"), "-std=c++11", "-Wall", "-Wextra", "-Werror",
                "-I", sketch, tests / "lighting_planner_cases.cpp",
                sketch / "LightingPlanner.cpp", sketch / "Devices.cpp", "-o", executable,
            ],
            check=True,
        )
        subprocess.run([executable], check=True, timeout=5)


if __name__ == "__main__":
    main()
