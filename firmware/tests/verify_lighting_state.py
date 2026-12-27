#!/usr/bin/env python3
"""Compile and test lighting estimates without Arduino or RadioLib stubs."""

import os
from pathlib import Path
import subprocess
import tempfile

from verify_legacy_parity import copy_sketch


def main():
    tests = Path(__file__).resolve().parent
    with tempfile.TemporaryDirectory(prefix="wavora-lighting-state-") as directory:
        sketch = Path(directory) / "wavora"
        copy_sketch(tests.parent / "wavora", sketch)
        executable = Path(directory) / "lighting-state"
        subprocess.run(
            [
                os.environ.get("CXX", "c++"), "-std=c++11", "-Wall", "-Wextra", "-Werror",
                "-I", sketch, tests / "lighting_state_cases.cpp",
                sketch / "LightingState.cpp", sketch / "Devices.cpp", "-o", executable,
            ],
            check=True,
        )
        subprocess.run([executable], check=True, timeout=5)


if __name__ == "__main__":
    main()
