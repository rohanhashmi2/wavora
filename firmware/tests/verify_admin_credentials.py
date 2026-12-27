#!/usr/bin/env python3
"""Verify the credential policy and USB frame parser using an independent crypto backend."""

import argparse
import os
from pathlib import Path
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ubsan", action="store_true")
    args = parser.parse_args()
    tests = Path(__file__).resolve().parent
    firmware = tests.parent / "wavora"
    openssl = os.environ.get("OPENSSL_DIR")
    includes = ["-I", str(Path(openssl) / "include")] if openssl else []
    libs = ["-L", str(Path(openssl) / "lib"), "-Wl,-rpath," + str(Path(openssl) / "lib")] if openssl else []
    sanitizer = ["-fsanitize=undefined", "-fno-sanitize-recover=all"] if args.ubsan else []
    with tempfile.TemporaryDirectory(prefix="wavora-admin-") as work:
        binary = Path(work) / "cases"
        subprocess.run([
            os.environ.get("CXX", "c++"), "-std=c++11", "-Wall", "-Wextra", "-Werror", "-pedantic",
            "-DWAVORA_ADMIN_HOST_TEST", *sanitizer, *includes, "-I", firmware,
            firmware / "AdminCredentials.cpp", tests / "admin_credentials_cases.cpp",
            *libs, "-lcrypto", "-o", binary,
        ], check=True, timeout=30)
        subprocess.run([binary], check=True, timeout=30)


if __name__ == "__main__":
    main()
