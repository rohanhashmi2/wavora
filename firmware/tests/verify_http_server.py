#!/usr/bin/env python3
"""Exercise the actual HTTP adapter against a deterministic SDK/task boundary."""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ubsan", action="store_true")
    args = parser.parse_args()
    tests = Path(__file__).resolve().parent
    firmware = tests.parent / "wavora"
    variants = (
        ("configured", '#define SECRET_SSID "mock"\n#define SECRET_PASS "mock"\n', (
            "lifecycle", "startup-race", "teardown-race", "task-failure", "start-failure", "route-failure",
            "error-route-failure", "stop-failure", "registration-cleanup-failure",
            "auth", "expiry", "capacity", "limits", "malformed", "credential-races", "client-disconnect",
        )),
        ("absent", None, ("disabled",)),
        ("ssid-only", '#define SECRET_SSID "mock"\n', ("disabled",)),
        ("password-only", '#define SECRET_PASS "mock"\n', ("disabled",)),
        ("empty-ssid", '#define SECRET_SSID ""\n#define SECRET_PASS "mock"\n', ("disabled",)),
        ("empty-password", '#define SECRET_SSID "mock"\n#define SECRET_PASS ""\n', ("disabled",)),
    )
    with tempfile.TemporaryDirectory(prefix="wavora-http-") as directory:
        root = Path(directory)
        # Stage an explicit allowlist so the owner’s local credential header is
        # never consulted through the compiler's quoted-include search.
        for name in ("HttpServer.cpp", "HttpServer.h", "WifiManager.h", "DiscoveryManager.h",
                     "BrowserAuth.cpp", "BrowserAuth.h", "BrowserPages.h", "AdminAccess.h", "AdminCredentials.h"):
            shutil.copyfile(firmware / name, root / name)
        (root / "freertos").mkdir()
        for name in ("Arduino.h", "WiFi.h", "esp_http_server.h", "esp_timer.h", "freertos/queue.h"):
            (root / name).write_text('#include "http_server_mock.h"\n')
        flags = ["-fsanitize=undefined", "-fno-sanitize-recover=all"] if args.ubsan else []
        for name, credentials, scenarios in variants:
            secrets = root / "arduino_secrets.h"
            if secrets.exists():
                secrets.unlink()
            if credentials is not None:
                secrets.write_text(credentials)
            executable = root / name
            subprocess.run([
                os.environ.get("CXX", "c++"), "-std=c++14", "-Wall", "-Wextra", "-Werror",
                "-pedantic", "-pthread", "-DARDUINO_ARCH_ESP32", "-Dgetpeername=mock_getpeername", *flags,
                "-I", root, "-I", tests, root / "HttpServer.cpp", root / "BrowserAuth.cpp",
                tests / "http_server_cases.cpp", "-o", executable,
            ], check=True, timeout=30)
            for scenario in scenarios:
                print(f"{name}: {scenario}", flush=True)
                subprocess.run([executable, scenario], check=True, timeout=5)


if __name__ == "__main__":
    main()
