# Wavora — Atmosphere, engineered.

Wavora is a local-first RF lighting controller built around an ESP32 and a CC1101 radio. The current Arduino firmware controls three floor lamps and an LED strip independently over USB Serial, with master power and selected-device brightness and temperature controls. It preserves the legacy RF commands and adds bounded Serial input, radio error handling, and recovery for the strip's estimated temperature cycle. RF transmission uses the ESP32 RMT peripheral at a 1 MHz tick and does not confirm lamp state.

**Milestone 2 baseline:** The owner [verified committed 2C.3 on hardware](docs/handoff.md#milestone-2-physical-verification) after a successful IDE Verify. The cause of the initial Serial corruption and apparent resets remains unknown; waveform timing and long-duration reliability were not measured.

**Milestone 3A:** The firmware tracks [per-device lighting estimates](docs/architecture.md#estimated-lighting-state) in RAM, starting unknown. Original handheld remotes can make them stale. The 3A revision passed host tests and [owner Arduino IDE Verify](docs/handoff.md#milestone-3a-verification-closeout).

**Milestone 3B:** The [lighting planner](docs/architecture.md#normalized-targets-and-relative-plans) maps integer percentages to native levels and calculates bounded relative steps. The revision passed host tests and [owner Arduino IDE Verify](docs/handoff.md#milestone-3b-verification-closeout).

**Milestone 3C is complete.** [Individual calibration and target execution](docs/radio-recovery.md#developer-lighting-commands) passed host tests, Arduino IDE Verify, and [owner-reported functional checks on all four lamps](docs/handoff.md#owner-hardware-verification). The reported levels are Serial estimates, not instrument measurements. Corrupted startup output recurred during upload; the board became responsive, but the cause remains unresolved.

**Milestone 3D is complete.** [Selected-device targets](docs/architecture.md#selected-device-global-targets) passed host tests and owner Arduino IDE Verify. The [3D verification closeout](docs/handoff.md#milestone-3d-verification-closeout) records the independent batch review and owner-reported functional hardware checks. These checks do not establish measured RF timing, actual light levels, or lamp acknowledgment. Intermittent startup Serial corruption remains unresolved.

## Hardware and software

- **Hardware to operate it:** ESP32-WROOM-32 development board, CC1101 433 MHz module with antenna, jumper wires, and a USB data cable. Follow the [wiring reference](docs/rf-reference.md#hardware-and-tooling), including the CC1101's 3.3 V supply. Build and host tests do not require connected hardware.
- **Arduino tooling:** Arduino IDE **2.3.11** and Espressif's `esp32` board package **4.0.0** were confirmed in the development environment. The firmware also requires **RadioLib**; **8.0.0** is the version specified in the RF reference, but the owner’s latest Verify report did not confirm the installed RadioLib version. Check Boards Manager and Library Manager for your installed versions.

## Build in Arduino IDE

1. Leave the repository files in their existing folders. Open [`firmware/wavora/wavora.ino`](firmware/wavora/wavora.ino) directly and keep its `.h` and `.cpp` modules in that same sketch folder.
2. Select **Tools → Board → DOIT ESP32 DEVKIT V1** (FQBN `esp32:esp32:esp32doit-devkit-v1`).
3. Choose **Sketch → Verify/Compile** to build without changing a connected board. **Upload** writes firmware to the board and requires the correct USB port; it is not needed to check the build.

### Optional home Wi-Fi

1. Copy [`firmware/wavora/arduino_secrets.h.example`](firmware/wavora/arduino_secrets.h.example) to `firmware/wavora/arduino_secrets.h`.
2. Edit only the ignored copy: uncomment `SECRET_SSID` and `SECRET_PASS` and set them to the name and passphrase of your secured **2.4 GHz** home network. These are C++ string literals; escape embedded quotes and backslashes as needed. Keep **Core Debug Level** set to **None**.
3. Verify using the same board selection. A missing file, missing definition, or empty value disables Wi-Fi without disabling Serial lighting control. To keep networking libraries out of the offline build, omit the file or leave at least one definition commented out. No separate library install is needed.

Do not share the secrets file or firmware built with real credentials; the compiled artifacts contain them. Share diagnostic logs only after removing private network details such as the local IP address. The firmware does not provide a Wi-Fi settings UI or persist Wi-Fi credentials separately.

## Administrator Setup and Recovery

Wavora uses one administrator account and generates a unique 256-bit access key instead of accepting a human-chosen password. The device stores only a verifier and cannot show the key again. Setup and recovery are USB-only; the HTTP page remains locked until usable administrator credentials are available.

Connect the board directly by USB, close Arduino Serial Monitor, and run the [local provisioning client](tools/admin/admin_usb.py) from the repository root in a trusted, non-logged interactive terminal. Replace `/dev/cu.usbserial-YOUR_PORT` with the USB port shown in Arduino IDE.

### Generate and save the administrator credentials

```sh
python3 tools/admin/admin_usb.py /dev/cu.usbserial-YOUR_PORT status
python3 tools/admin/admin_usb.py /dev/cu.usbserial-YOUR_PORT create
```

1. Run `status` first. Use `create` only if it reports `unprovisioned`. An `unsupported credential profile` cannot be verified or replaced by this firmware.
2. At the confirmation prompt, type `CONFIRM` and press Return. After saving the record, the client displays the username `admin` and the new access key once.
3. In Apple Passwords, create a login entry for `wavora.local`. Save `admin` as the username and paste the full access key into the **Password** field. Do not copy the key into documentation, shell commands, or logs.

### Recover a forgotten or lost access key

With the same direct USB connection and Serial Monitor closed, run:

```sh
python3 tools/admin/admin_usb.py /dev/cu.usbserial-YOUR_PORT recover
```

1. When asked `Replace the current record without its key over physical USB? Type CONFIRM:`, type `CONFIRM` and press Return. You do not need the old key.
2. After Wavora saves the replacement, update the **Password** field in your Apple Passwords entry with the newly displayed key. **The previous key stops working as soon as the replacement is saved.**

See the [administrator USB guide](tools/admin/README.md) for verification and rotation commands. Enter existing keys only at the client's non-echoing prompt. Never use a network serial bridge for provisioning. If the response is lost, check `status` before taking any further action; a replacement may already have been saved.

## Customize household labels and scenes

Edit [`HouseholdConfig.h`](firmware/wavora/HouseholdConfig.h) in the sketch folder, then use Arduino IDE **Verify** and upload normally when ready. Each `Light01`–`Light04` row has a display name and a room name. Row order is irrelevant. Labels and scene names use 1–48 UTF-8 bytes with no control characters or leading/trailing ASCII spaces. Names appear in Serial and the device catalog; rooms are configuration-only.

Each of the six scenes lists one to four lamps with `On(device, brightnessPercent)` or `Off(device)`. Omitted lamps are left unchanged. Target declaration order does not affect dispatch. Keep the existing scene identities, REST keys and catalog order. Brightness must be a genuine integer percentage from 0 to 100, not `bool` or a floating value; `Off` is explicit power-off, and `On(device, 0)` is minimum brightness. Empty scenes and malformed configuration fail Verify. The six default scenes still name all four lamps.

The REST IDs are `light-01`, `light-02`, `light-03`, and `light-04`, in Serial shortcut order `1`, `2`, `3`, `4`. Update API paths or selections that used the old REST keys; there are no aliases. Changing a label, room or scene target does not change the RF destination or shortcut.

## Use Serial

On a board running Wavora, open Serial Monitor at **115200 baud** and select **Newline** (LF) or **Both NL & CR** (CRLF). Send `m` for the menu, `11` to turn Light01 on, `10` to turn it off, `2+` to brighten Light02, `3-` to dim Light03, `4w` to warm Light04, or `a0` to turn all supported lights off. The first character selects the lamp, the second is the action. The former `r/l/s/t` device shortcuts are rejected. Commands are case-insensitive; a line is not processed until LF arrives. See the [command and recovery guide](docs/radio-recovery.md#serial-input) and the [RF command reference](docs/rf-reference.md#device-registry).

Mutations print `Request <id> accepted.` and later `Request <id> completed.` or `failed`, followed by the detailed result. Four pending requests fit behind the active operation; additional submissions are explicitly rejected when that queue is full. `jobs` reports worker health, active and pending IDs, result capacity, and memory diagnostics. `state` and `temp` read the last published estimates even while the worker is busy.

`net` reports Wi-Fi status, retry count, time until the next retry, local IPv4 and signal when available, and free heap. Each attempt has a 15-second deadline. After failure, timeout, or link loss, Wavora retries after 2, 4, 8, 16, 32, then 60 seconds between attempts. Successful IPv4 acquisition resets the count and backoff. If Wi-Fi cannot be shut down safely, automatic retries halt; Serial lighting remains available. The installed core can make one internal retry on its first disconnect.

For individual testing, `state 1` reports estimates, `cal 1` calibrates warmest temperature then minimum brightness, and `cal 1 b` calibrates brightness without changing temperature intentionally. `set 1 t 80` and `set 1 b 50` request one normalized target at a time. An ordinary successful temperature target in established normal mode keeps a known brightness estimate. Cycle, Night light, unknown mode and uncertain RF still invalidate brightness; recalibrate explicitly when that estimate is unknown. These commands do not power on lamps and can occupy the worker for several seconds.

Use `set a b 50` for all eligible lamps or `set a t 80 124` to adjust only Light01, Light02 and Light04. Off, unknown-power and persistently disabled lamps are reported as skipped; a preflight refusal on an eligible lamp stops the whole batch before RF. Master `a1`/`a0` skip disabled lamps and still ignore selection. `disable 1` / `enable 1` persist availability without sending RF. `devices` shows the published flags, a configuration fault, or `unavailable` until the worker has loaded settings.

Try `scene cozy` or `scene movie` for a [fixed power and brightness scene](docs/architecture.md#fixed-lighting-scenes). Activation may visibly power or calibrate lamps as needed. It uses the current temperature preference, which starts at Warm after restart. The lamps remain independently controllable.

Use `temp` to see the preference, `temp cool` to change it, or `temp neutral 12` to adjust only Light01 and Light02 now. The preference still applies globally to future scenes. The operation never powers on lamps and keeps each lamp's previous estimated brightness. When that estimate remains known, no brightness homing or restoration is sent. If brightness is unknown, the request is refused until explicit calibration. Wait for its result before deciding what recovery is needed. See the [temperature commands and recovery](docs/radio-recovery.md#temperature-preferences).

## Local discovery

On configured firmware, `net` also reports discovery for `wavora.local`: **inactive** without a usable station IPv4, **available** when the ESP32 registered it locally, or **failed** while waiting to retry discovery. Wi-Fi can work even if discovery fails. The numeric IPv4 from `net` remains the fallback.

On a Mac on the same local network, run `dns-sd -G v4 wavora.local`. Compare the returned address with `net`; press **Ctrl-C** to stop the continuing lookup. A locally registered name is not proof another device can resolve it. Client isolation, blocked multicast, and duplicate hostnames can prevent reliable resolution. Use one Wavora per multicast domain for this milestone; there is no application-level collision detection or renaming.

On the owner's trusted LAN, open `http://wavora.local/`. If provisioned, sign in as `admin` using the access key saved in Apple Passwords, then use **Sign out** when finished. **This HTTP connection does not encrypt the access key or session.** Never port-forward the service or expose it publicly. The dashboard shows live estimates and supports individual and master power, one-click scenes, individual and master brightness, and temperature. Master Brightness applies one normalized target to eligible estimated-on lights, or steps each included light by one native level. Use **Details** to inspect the selected scene's targets without sending a command. Settings changes which devices Wavora can control without turning them off. **Resync** resets eligible estimated-on lights to minimum brightness, optionally also to warmest temperature, only after confirmation. Night light is not a dashboard control. The authenticated API supports [lighting reads](docs/web-architecture.md#implemented-4c3b-read-only-rest-contract) and [typed lighting mutations](docs/web-architecture.md#implemented-4c3c-lighting-mutations); USB Serial still works. `net` reports network/HTTP status; `jobs` reports queue and worker status. The server does not advertise an HTTP service record; use numeric IPv4 only for diagnostics, since HTTP requires the `wavora.local` host.

The browser can retain the sign-in cookie for up to 30 days. Wavora ends sessions after seven days of inactivity or 30 days from sign-in, whichever comes first. Sessions are held only in RAM, so restarting Wavora still requires signing in again.

## Run host tests

Use Python 3 and a C++ compiler with C++11 support (C++14 for the HTTP adapter tests). No Arduino tooling, ESP32, or CC1101 is needed for these tests. Run from the repository root:

```sh
python3 firmware/tests/verify_legacy_parity.py
python3 firmware/tests/verify_radio_failures.py
python3 firmware/tests/verify_radio_failures.py --mock-wifi
python3 firmware/tests/verify_radio_failures.py --mock-wifi-incomplete ssid
python3 firmware/tests/verify_radio_failures.py --mock-wifi-incomplete password
python3 firmware/tests/verify_radio_failures.py --mock-wifi-incomplete missing-ssid
python3 firmware/tests/verify_radio_failures.py --mock-wifi-incomplete missing-password
python3 firmware/tests/verify_lighting_state.py
python3 firmware/tests/verify_lighting_planner.py
python3 firmware/tests/verify_request_scheduler.py
python3 firmware/tests/verify_http_server.py
python3 firmware/tests/verify_dashboard.py
python3 firmware/tests/verify_rmt_symbols.py
python3 firmware/tests/verify_rmt_lifecycle.py
python3 firmware/tests/verify_sparse_scenes.py
python3 firmware/tests/verify_device_settings.py
```

`verify_device_settings.py` also compiles the production ESP32 `DeviceSettingsNvs.cpp` branch against a host NVS mock. That adapter suite covers missing records, malformed blobs, open/set/commit/read-back failures, `ESP_ERR_NVS_REMOVE_FAILED` after a write, handle cleanup, and FIFO RF blocking after an ambiguous persist.

`verify_dashboard.py` uses locally installed Chromium or Chrome (override with `--browser /path/to/chromium`) and synthetic data; no JavaScript packages, credentials or hardware are needed. Alternatively, run `python3 firmware/tests/verify_dashboard.py --serve --port 8766` and open `http://127.0.0.1:8766/` for the preview. In a Chromium browser, `/test?width=1200`, `/test?width=390` and `/test?width=320` run assertions; a passing run redirects to `/` and sets `document.querySelector('.app').dataset.testResult` to `pass`.

For the administrator policy tests, run `python3 firmware/tests/verify_admin_credentials.py` with existing OpenSSL headers and `libcrypto` available to the host compiler. Set `OPENSSL_DIR` if they are outside its default search paths. The test uses an independent host crypto backend, not ESP32 hardware.

The scripts default to `c++`; set `CXX` to override it (for example, `CXX=clang++ python3 firmware/tests/verify_legacy_parity.py`). On macOS, if the default compiler, SDK, or temporary directory is inaccessible, the following worked with full Xcode installed at its default location. Set these in the same shell and rerun the test commands:

```sh
export TMPDIR=/tmp
export SDKROOT=/Applications/Xcode.app/Contents/Developer/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk
export CXX=/Applications/Xcode.app/Contents/Developer/Toolchains/XcodeDefault.xctoolchain/usr/bin/clang++
```

Parity checks all 34 RF words, reconstructed pulse timings against the legacy software transmitter, radio calls, and legacy Serial result text. RMT tests check native `rmt_data_t` conversion, reserved-memory bounds, timeout, initialization and deinitialization faults, and rejection of later transmissions after a latched GPIO-ownership fault. Host integration tests also check async admission, snapshots, FIFO delivery, backpressure, and worker startup failure with mocked FreeRTOS APIs. Standalone state and planner tests exercise estimate transitions and normalized mapping without Arduino or RadioLib stubs. Host tests do not measure actual pulse widths, RF emissions, or lamp response.

## Repository layout

- [`firmware/wavora/`](firmware/wavora/) — `wavora.ino` handles Serial I/O; `SerialLineParser` frames input; `CommandService` dispatches commands and owns `LightingState`; `CommandResolver`, `Actions`, `Devices`, and `RfProtocol` define and resolve commands; `RfPulseEncoder` builds the five-repeat waveform; `RfTransmitter` drives the CC1101 through ESP32 RMT. `LightingPlanner` only calculates plans.
- `LightingRequests` and `RequestScheduler` define typed requests, execution outcomes, and a shared four-pending FIFO. `LightingWorker` owns the dedicated ESP32 task and publishes snapshots. Serial drains its own four result slots; HTTP-origin work has separate bounded history.
- [`firmware/legacy/`](firmware/legacy/) — preserved original controller used as the parity reference.
- [`firmware/tests/`](firmware/tests/) — host parity, failure-injection, and Serial input checks.
- [`tools/`](tools/) — [administrator USB client](tools/admin/README.md), [HTTP/HTTPS resource probe](tools/web-probe/README.md), and preserved [frequency scanner](tools/frequency-scanner/FREQUENCY_SCANNER/FREQUENCY_SCANNER.ino) and [pulse capture](tools/pulse-capture/PULSE_CAPTURE/PULSE_CAPTURE.ino) sketches. Each archived sketch keeps its matching Arduino folder inside its descriptive tool folder.
- [`docs/`](docs/) — [RF reference](docs/rf-reference.md), [radio recovery](docs/radio-recovery.md), [architecture](docs/architecture.md), [design system](docs/design-system.md), and [verification history](docs/handoff.md). Contributor guidance is in [AGENTS.md](AGENTS.md).

## Roadmap

**Milestone 3 is complete.** The 3E.2 temperature controls passed host tests and owner Arduino IDE Verify. The [3E.2 closeout](docs/handoff.md#milestone-3e2-verification-closeout) records the owner-reported functional checks separately from the independent simulated tests. Neither establishes measured RF timing, actual light output, wall-clock duration, or lamp acknowledgment.

**Milestone 4A.1 is complete.** The [verification closeout](docs/handoff.md#milestone-4a1-verification-closeout) records the scheduler's host checks, owner Arduino IDE Verify, and owner-reported regression checks of the then-synchronous Serial path.

**Milestones 4A.2 and 4A are complete.** The [4A.2 closeout](docs/handoff.md#milestone-4a2-verification-closeout) records the successful owner Arduino IDE Verify, owner-reported hardware checks and runtime diagnostics, and independent scheduler simulation. Full integration ASan coverage remains outstanding due to a reproduced macOS sanitizer startup deadlock. Lighting requests still execute one at a time; excessive input can overflow the UART independently of the request queue.

**Milestone 4B.1 is complete.** The owner verified both Wi-Fi build configurations in Arduino IDE and reported that Serial lighting continued to work without Wi-Fi, while connecting, while connected, and after link loss. The [4B.1 closeout](docs/handoff.md#milestone-4b1-verification-closeout) records the functional checks, sampled resource measurements, and independent simulation separately. On-air RF timing and long-duration reliability were not measured.

**Milestone 4B.2 is complete for the tested scope.** The owner verified the configured build in Arduino IDE and reported recovery from a router outage without resetting the ESP32. The [4B.2 closeout](docs/handoff.md#milestone-4b2-verification-closeout) records the hardware checks, sampled memory, independent simulation, and deferred integration checks.

**Milestones 4B.3 and 4B are complete for the tested scope.** The owner verified the configured build in Arduino IDE, resolved `wavora.local` from macOS, and ran a lighting scene with discovery active. The [4B.3 closeout](docs/handoff.md#milestone-4b3-verification-closeout) records the results and remaining checks.

**4C.0 and 4C.1 are complete for the tested scope.** The [web architecture](docs/web-architecture.md) and [probe closeout](docs/handoff.md#milestone-4c1-verification-closeout) record the owner’s real-radio HTTP and HTTPS measurements. Wavora V1 will use ESP-IDF HTTP at `http://wavora.local`, retain the existing partition layout, and leave HTTPS as an optional future enhancement. HTTP does not encrypt credentials or sessions. Deployment is limited to the owner’s trusted LAN, with no port forwarding or public internet access.

**4C.2A — production HTTP server foundation is complete for the tested scope.** The [owner closeout](docs/handoff.md#milestone-4c2a-verification-closeout) records the real-radio build, locked page in Safari, HTTP responses during Cozy, and remaining checks. Chrome compatibility is deferred to final acceptance.

**4C.2C — browser sessions and authorized read-only routes — and 4C.2 are complete for the [owner-verified scope](docs/handoff.md#4c2c-owner-verification-closeout).** [4C.3A — transport-aware scheduling and bounded HTTP job retention](docs/handoff.md#4c3a-verification-closeout), [4C.3B — authenticated read-only REST](docs/handoff.md#4c3b-verification-closeout), and [4C.3C — authenticated lighting mutations](docs/handoff.md#4c3c-verification-closeout) are complete for the tested scope only. [4C.3D.2 — stable identities and household labels](docs/handoff.md#4c3d2-hardware-closeout) and [4C.3D.2B — neutral Serial shortcuts](docs/handoff.md#4c3d2b-hardware-closeout) are complete for the owner-tested scope. [4C.3D.3A — compile-time scene configuration](docs/handoff.md#4c3d3a-hardware-closeout) is complete for the owner-tested scope. [4C.3D.3B — compile-time sparse scene membership](docs/handoff.md#4c3d3b-hardware-closeout) is complete for the owner-tested scope. [4C.3D.4 — persistent device enable/disable](docs/handoff.md#4c3d4-hardware-closeout) is complete for the owner-tested scope. The [RMT transmitter](docs/handoff.md#rmt-verification-closeout) is complete for the owner-tested scope.

The [read-only dashboard](docs/handoff.md#4c4-owner-closeout), [4C.5A](docs/handoff.md#4c5a-owner-closeout) and [4C.5B](docs/handoff.md#4c5b-owner-closeout) have owner verification for the documented scope. [4C.5C — Resync and dashboard refinement](docs/handoff.md#4c5c-owner-closeout) has owner verification for the documented scope. The [UI polish follow-up](docs/handoff.md#4c5c-ui-polish-follow-up) is ready for independent review. [4C.5D — Master brightness controls](docs/handoff.md#milestone-4c5d-master-brightness-controls) is ready for independent review.

No repository license has been selected.
