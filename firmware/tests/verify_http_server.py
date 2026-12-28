#!/usr/bin/env python3
"""Exercise the actual HTTP adapter against a deterministic SDK/task boundary."""

import argparse
import json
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
    mock_credentials = '#define SECRET_SSID "mock"\n#define SECRET_PASS "mock"\n'
    variants = (
        ("configured", mock_credentials, (
            "lifecycle", "startup-race", "teardown-race", "task-failure", "start-failure", "route-failure",
            "error-route-failure", "stop-failure", "registration-cleanup-failure",
            "auth", "expiry", "capacity", "limits", "malformed", "credential-races", "client-disconnect",
            "rest-auth", "rest-schema", "rest-jobs",
            "mutation-routes", "mutation-denied", "mutation-jobs", "mutation-enabled",
        )),
        ("absent", None, ("disabled",)),
        ("ssid-only", '#define SECRET_SSID "mock"\n', ("disabled",)),
        ("password-only", '#define SECRET_PASS "mock"\n', ("disabled",)),
        ("empty-ssid", '#define SECRET_SSID ""\n#define SECRET_PASS "mock"\n', ("disabled",)),
        ("empty-password", '#define SECRET_SSID "mock"\n#define SECRET_PASS ""\n', ("disabled",)),
        ("custom-labels", mock_credentials, ("rest-schema", "mutation-routes")),
        ("sparse-scenes", mock_credentials, ("rest-sparse", "mutation-sparse")),
    )
    with tempfile.TemporaryDirectory(prefix="wavora-http-") as directory:
        root = Path(directory)
        # Stage an explicit allowlist so the owner’s local credential header is
        # never consulted through the compiler's quoted-include search.
        for name in ("HttpServer.cpp", "HttpServer.h", "WifiManager.h", "DiscoveryManager.h",
                     "BrowserAuth.cpp", "BrowserAuth.h", "BrowserPages.h", "AdminAccess.h", "AdminCredentials.h",
                     "DashboardPage.h", "DashboardScript.h",
                     "LightingWorker.h", "DeviceSelection.h", "DeviceSettings.h", "HouseholdConfig.h",
                     "RfTransmitter.h", "RfProtocol.h"):
            shutil.copyfile(firmware / name, root / name)
        modules = ("Actions", "CommandResolver", "CommandService", "Devices", "DeviceSettings", "LightingPlanner",
                   "LightingRequests", "LightingState", "RequestScheduler", "RestRead", "RestWrite", "Scenes")
        for module in modules:
            for suffix in (".h", ".cpp"):
                name = module + suffix
                shutil.copyfile(firmware / name, root / name)
        shutil.copyfile(firmware / "LightingExecution.cpp", root / "LightingExecution.cpp")
        shutil.copyfile(tests / "reference_household_config.h", root / "HouseholdConfig.h")
        sparse_config = (tests / "sparse_household_config.h").read_text(encoding="utf-8")
        (root / "freertos").mkdir()
        for name in ("Arduino.h", "WiFi.h", "esp_http_server.h", "esp_timer.h", "freertos/queue.h"):
            (root / name).write_text('#include "http_server_mock.h"\n')
        (root / "freertos/FreeRTOS.h").write_text("#pragma once\n")
        (root / "freertos/semphr.h").write_text("using StaticSemaphore_t = int;\nusing SemaphoreHandle_t = void*;\n")
        (root / "freertos/task.h").write_text("using TaskHandle_t = void*;\n")
        flags = ["-fsanitize=undefined", "-fno-sanitize-recover=all"] if args.ubsan else []
        for name, credentials, scenarios in variants:
            labels = ["Corner Right", "Corner Left", "Spiral Lamp", "LED Strip"]
            if name == "sparse-scenes":
                (root / "HouseholdConfig.h").write_text(sparse_config, encoding="utf-8")
            elif name == "custom-labels":
                config = root / "HouseholdConfig.h"
                original = config.read_text(encoding="utf-8")
                rows = [line for line in original.splitlines() if line.startswith("  {DeviceId::")]
                labels[0] = 'Café "North" \\ ☀ 🌙'
                labels[1] = "x" * 48
                reordered = original.replace("\n".join(rows), "\n".join(reversed(rows)))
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
                config.write_text(reordered.replace('"Corner Right"', r'"Café \"North\" \\ ☀ 🌙"')
                                  .replace('"Corner Left"', f'"{labels[1]}"')
                                  .replace('"Living Room"', '"Private test room"'), encoding="utf-8")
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
                *(root / f"{module}.cpp" for module in modules), root / "LightingExecution.cpp",
                tests / "http_server_cases.cpp", "-o", executable,
            ], check=True, timeout=30)
            for scenario in scenarios:
                print(f"{name}: {scenario}", flush=True)
                if scenario in ("rest-sparse", "mutation-sparse") or (
                        scenario.startswith("rest-") and scenario != "rest-auth"):
                    output = subprocess.check_output([executable, scenario], text=True, timeout=5)
                    documents = {}
                    for line in output.splitlines():
                        if line.startswith("JSON "):
                            _, key, body = line.split(" ", 2)
                            documents[key] = json.loads(body)
                        else:
                            print(line)
                    check_rest(scenario, documents, labels)
                else:
                    subprocess.run([executable, scenario], check=True, timeout=5)


def check_rest(scenario, docs, labels):
    ids = ["light-01", "light-02", "light-03", "light-04"]
    if scenario == "rest-sparse":
        scenes = docs["scenes"]["scenes"]
        assert [s["id"] for s in scenes] == ["cozy", "movie", "gaming", "hangout", "late-night", "ambient"]
        assert [[t["deviceId"] for t in scene["targets"]] for scene in scenes] == [
            ["light-01"], ["light-02", "light-04"], ["light-01", "light-03", "light-04"],
            ids, ["light-01"], ["light-03"],
        ]
        assert [[t["brightnessPercent"] for t in scene["targets"]] for scene in scenes] == [
            [75], [0, None], [50, None, 75], [100, 100, 50, 50], [30], [None],
        ]
        assert scenes[1]["targets"][0]["power"] == "on" and scenes[1]["targets"][1]["power"] == "off"
        return
    if scenario == "mutation-sparse":
        scene = docs["scene"]["result"]
        assert scene["status"] == "completed"
        assert [d["deviceId"] for d in scene["devices"]] == ["light-01"]
        assert scene["devices"][0]["status"] == "completed"
        return
    if scenario == "rest-schema":
        assert docs["devices"]["configuration"] == "ok"
        devices = docs["devices"]["devices"]
        assert [d["id"] for d in devices] == ids
        assert [d["name"] for d in devices] == labels
        for index, device in enumerate(devices):
            assert set(device) == {"id", "name", "enabled", "capabilities", "nativeRanges"}
            assert device["enabled"] is True
            highest = 10 if index == 3 else 6
            assert device["nativeRanges"] == {
                dim: {"min": 0, "max": highest} for dim in ("brightness", "temperature")
            }
            assert device["capabilities"] == {
                "power": True, "relativeBrightness": True, "relativeTemperature": True, "nightMode": True,
                "temperatureCycle": "software_presets" if index == 3 else "native",
                "temperaturePresetsKelvin": [2700, 4000, 6500] if index == 3 else [],
            }
        scenes = docs["scenes"]["scenes"]
        assert [s["id"] for s in scenes] == ["cozy", "movie", "gaming", "hangout", "late-night", "ambient"]
        assert all([target["deviceId"] for target in scene["targets"]] == ids for scene in scenes)
        assert [[t["brightnessPercent"] for t in s["targets"]] for s in scenes] == [
            [75, 75, 50, None], [None, None, None, 50], [75, 75, None, 75],
            [100, 100, 50, 50], [30, 30, None, None], [None, None, 30, 30],
        ]
        assert all(t["power"] == ("off" if t["brightnessPercent"] is None else "on")
                   for scene in scenes for t in scene["targets"])
        initial, active, finished = (docs[name] for name in ("initial", "active", "finished"))
        assert all([device["id"] for device in state["devices"]] == ids for state in (initial, active, finished))
        assert initial["bootId"] == finished["bootId"] == "fedcba9876543210"
        assert initial["lastFinished"] is None and not initial["active"]
        assert initial["configuration"] == "ok"
        for device in initial["devices"]:
            assert device["enabled"] is True
            assert device["power"] == device["mode"] == {"quality": "unknown", "value": None}
            assert device["brightness"] == device["temperature"] == {
                "quality": "unknown", "native": None, "percent": None,
            }
        assert active == dict(initial, active=True)
        assert not finished["active"] and finished["lastFinished"] == "00000001"
        assert finished["temperaturePreference"] == "cool"
        right, left, spiral, strip = finished["devices"]
        assert right["power"] == {"quality": "estimated", "value": "on"}
        assert right["mode"] == {"quality": "estimated", "value": "normal"}
        assert right["brightness"] == {"quality": "estimated", "native": 0, "percent": 0}
        assert right["temperature"] == {"quality": "estimated", "native": 3, "percent": 50}
        assert left["power"] == {"quality": "estimated", "value": "off"}
        assert spiral == initial["devices"][2] and strip["temperature"] == initial["devices"][3]["temperature"]
        assert docs["escaped"] == 'quote" backslash\\ control\x01 tab\t café'
    else:
        jobs = docs["list"]["jobs"]
        assert [j["status"] for j in jobs] == ["executing", "pending", "completed", "failed"]
        assert [j["id"][-8:] for j in jobs] == ["00000004", "00000006", "00000002", "00000003"]
        assert all(j["id"].startswith("fedcba9876543210-") and set(j) == {"id", "status"} for j in jobs)
        assert docs["list"]["queue"] == {"pendingCapacity": 4, "pendingAvailable": 2, "workerReady": True,
                                         "idsAvailable": True, "networkAdmission": True}
        assert docs["pending"] == jobs[1] and docs["executing"] == jobs[0]
        assert docs["done"]["result"] == {"kind": "individual", "status": "sent",
                                          "devices": [{"deviceId": ids[0], "status": "sent"}]}
        failed = docs["failed"]["result"]
        assert failed["kind"] == "all" and failed["status"] == "interrupted"
        assert failed["devices"][0] == {"deviceId": ids[0], "status": "radio_error", "radioOutcome": "uncertain"}
        assert all(item["status"] == "not_attempted" for item in failed["devices"][1:])
        assert docs["preflight"]["result"]["devices"][0]["execution"] == {
            "status": "rejected", "sentCount": 0, "reason": "device_not_estimated_on",
        }
        assert docs["empty"]["jobs"] == [jobs[0], jobs[1]]
        batch = docs["batch"]["result"]
        assert batch["status"] == "preflight_rejected"
        assert [d["status"] for d in batch["devices"]] == ["rejected"] + ["skipped_unknown_power"] * 3
        scene = docs["scene"]["result"]
        assert scene["status"] == "completed" and all(d["status"] == "skipped" for d in scene["devices"])
        for result in (failed, batch, scene):
            assert [d["deviceId"] for d in result["devices"]] == ids
        assert docs["preflight"]["result"]["devices"][0]["deviceId"] == ids[2]
        assert all("word" not in repr(doc) and "cleanupCode" not in repr(doc) and "-82" not in repr(doc)
                   for doc in docs.values())


if __name__ == "__main__":
    main()
