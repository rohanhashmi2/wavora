# Testing and verification

Wavora separates host-side logic verification, browser tests, production compilation and physical lamp checks. Each establishes a different property: a host simulation or completed RF send is not proof of physical lamp response.

## Prerequisites

Run commands from the repository root.

- Python 3.
- C++ compiler with C++11 support (C++14 for HTTP adapter tests).
- OpenSSL headers and `libcrypto` for administrator credential tests.
- Local Chromium or Chrome for browser tests.
- Node.js for JavaScript syntax checks.
- Arduino IDE, ESP32 board package and RadioLib for production Verify and upload; see the [README](../README.md).

Host and synthetic browser tests require no connected board, actual RF hardware or Wi-Fi credentials. Tests use fixtures and mocked interfaces. The host suites default to `c++`; use `CXX` to select a compiler.

### macOS toolchain

If the default compiler, SDK or temporary-directory configuration is inaccessible, the following environment works with full Xcode installed in its default location:

```sh
export TMPDIR=/tmp
export SDKROOT=/Applications/Xcode.app/Contents/Developer/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk
export CXX=/Applications/Xcode.app/Contents/Developer/Toolchains/XcodeDefault.xctoolchain/usr/bin/clang++
```

Set `OPENSSL_DIR` if OpenSSL is outside the compiler's default search paths. For example, on a Homebrew installation where that directory exists:

```sh
export OPENSSL_DIR=/opt/homebrew/opt/openssl@3
```

These are environment workarounds, not required project configuration. Do not install or change toolchains merely to edit documentation.

## General checks and linting

There is no dedicated repository-wide lint or formatting configuration. Use the existing compiler checks, JavaScript syntax checks and Git whitespace checks. Do not claim a linter was run if only syntax or whitespace was checked.

```sh
git --no-optional-locks diff --check
node --check firmware/tests/dashboard_cases.js
```

The dashboard and authentication JavaScript are embedded in C++ headers. For script changes, extract the actual JavaScript payload to a temporary `.js` file, then run `node --check` on that file, not the containing C++ header. The browser fixture and HTTP adapter tests additionally exercise the served assets.

For documentation changes, check local Markdown paths and heading anchors, code fences and consistency with the implementation. The repository has no tracked standalone documentation-link validation script.

## Host regression suites

Run only the suites that cover the changed behavior and its relevant boundaries. A full regression is useful before a significant firmware release or cross-cutting change.

| Command (from repository root) | Coverage |
| --- | --- |
| `python3 firmware/tests/verify_legacy_parity.py` | Original 34 RF words, reconstructed pulses and command parity |
| `python3 firmware/tests/verify_rmt_symbols.py` | Native RMT symbol encoding, capacity and legacy waveform equivalence |
| `python3 firmware/tests/verify_rmt_lifecycle.py` | RMT lifecycle, timeout and GPIO ownership faults |
| `python3 firmware/tests/verify_radio_failures.py` | Radio errors, Serial input, lighting execution, selected targets, scenes, preference and worker behavior |
| `python3 firmware/tests/verify_lighting_state.py` | Estimate transitions, invalidation, mode and native ranges |
| `python3 firmware/tests/verify_lighting_planner.py` | Normalized targets, rounding, relative plans and refusal rules |
| `python3 firmware/tests/verify_request_scheduler.py` | FIFO, admission, concurrency, results and backpressure |
| `python3 firmware/tests/verify_sparse_scenes.py` | Scene membership and compile-time validation |
| `python3 firmware/tests/verify_device_settings.py` | Persistent availability and production NVS adapter against host mocks |
| `python3 firmware/tests/verify_admin_credentials.py` | Credential issuance, validation, replacement and crypto policy |
| `python3 firmware/tests/verify_http_server.py` | HTTP lifecycle, authentication, CSRF, routes, job IDs, request validation and mutations |
| `python3 firmware/tests/verify_dashboard.py` | Synthetic dashboard layout and behavior in Chromium |

Run the complete tracked suite when appropriate:

```sh
for suite in firmware/tests/verify_*.py; do
  python3 "$suite" || exit 1
done
```

These tests compile actual relevant production modules against host mocks where required. They do not establish physical ESP32 timing, NVS power-loss durability, production memory headroom, or successful RF reception.

### Network configuration variants

For changes involving Wi-Fi, discovery or configured/offline builds, include:

```sh
python3 firmware/tests/verify_radio_failures.py --mock-wifi
python3 firmware/tests/verify_radio_failures.py --mock-wifi-incomplete ssid
python3 firmware/tests/verify_radio_failures.py --mock-wifi-incomplete password
python3 firmware/tests/verify_radio_failures.py --mock-wifi-incomplete missing-ssid
python3 firmware/tests/verify_radio_failures.py --mock-wifi-incomplete missing-password
```

### Sanitizers

Run the supported undefined-behavior sanitizer variants when changing the relevant components:

```sh
python3 firmware/tests/verify_http_server.py --ubsan
python3 firmware/tests/verify_admin_credentials.py --ubsan
python3 firmware/tests/verify_radio_failures.py --sanitizer undefined
```

The radio integration suite also supports `--sanitizer address`. Full integration AddressSanitizer coverage remains incomplete because sanitizer startup previously deadlocked in the macOS environment. A sanitizer launch failure is not a passing test, and a host sanitizer result does not establish hardware reliability.

## Dashboard browser tests

```sh
python3 firmware/tests/verify_dashboard.py
```

To select an installed browser:

```sh
python3 firmware/tests/verify_dashboard.py --browser /path/to/chromium
```

The preview is synthetic and does not read a real hub, use credentials or transmit RF. For interactive browser verification:

```sh
python3 firmware/tests/verify_dashboard.py --serve --port 8766
```

Open `http://127.0.0.1:8766/`. In Chromium with matching viewport dimensions, the following paths run assertions:

| Path | Viewport width |
| --- | ---: |
| `/test?width=1200` | 1,200 px |
| `/test?width=390` | 390 px |
| `/test?width=320` | 320 px |

A passing run redirects to `/` and sets `document.querySelector('.app').dataset.testResult` to `pass`. Stop the preview server when finished. Do not leave generated files or background processes running.

Standalone headless dump-DOM testing has encountered launch/time-budget and viewport-size failures; interactive IDE Chromium assertions passed at the three specified widths. Distinguish these results instead of describing every headless run as successful.

## Select checks by change

| Change | Expected checks |
| --- | --- |
| Documentation only | Markdown links/anchors, content consistency and `git diff --check`. No firmware build or runtime regression. |
| Text or visual-only dashboard change | Inspect changed markup/CSS/JS, check syntax as applicable, and test affected layout or interaction where necessary. |
| Dashboard command or polling behavior | JavaScript syntax, dashboard assertions and relevant HTTP tests. |
| REST API or authentication | HTTP and relevant credential, scheduler or device-settings suites; supported UBSan variants. |
| Lighting state or planning | State, planner, scheduler and radio execution regressions; focused dashboard checks when displayed estimates change. |
| RF encoding or transmitter | Legacy parity, RMT symbols/lifecycle, radio regressions and production Verify. Physical waveform or lamp checks when explicitly approved. |
| Wi-Fi or network lifecycle | Configured/offline variants and relevant HTTP/radio checks. |
| Production release or broad integration change | Relevant/full host suites, production Verify and focused hardware verification. |

Avoid rebuilding identical baselines, rerunning unrelated suites, or regenerating the same browser captures for small changes. Report actual commands, failures and results. Never substitute stub-build figures for the production build.

## Production build

In Arduino IDE, open [`firmware/wavora/wavora.ino`](../firmware/wavora/wavora.ino), select DOIT ESP32 DEVKIT V1 and Core Debug Level None. Use **Verify/Compile** with the configured production Wi-Fi setup and real RadioLib. See [README setup](../README.md#getting-started).

Verify compiles without writing to the board. Upload requires a deliberate decision and the correct USB port. Radio-stub and synthetic-Wi-Fi builds are scratch comparison artifacts only; never upload them.

### Current production measurements

Measured for the production build with normal-mode relative temperature brightness preservation:

| Resource | Used / observed | Limit or context |
| --- | ---: | --- |
| Application flash | 1,200,098 bytes (91.56%) | 1,310,720 bytes; 110,622 bytes remaining |
| Static RAM | 57,352 bytes (17.50%) | 327,680 bytes; 270,328 bytes reported remaining |
| Runtime free heap | 191,832 bytes | Connected idle sample from `net` and `jobs` |
| Minimum free lighting worker stack | 5,404 bytes | Sampled high-water diagnostic; 8,192-byte allocated stack |
| Wi-Fi signal | −40 dBm | Connected sample |
| Wi-Fi retries | 0 | Connected sample |
| Request queue | Empty | No active or pending jobs; no retained results |

Production Verify and upload succeeded. Wi-Fi, mDNS and HTTP were operational. These are point samples, not worst-case guarantees. Static RAM, free heap and unused task stack are different metrics and must not be added together. Retain flash headroom and measure current configured builds after material changes.

Arduino IDE 2.3.11 and ESP32 board package 4.0.0 are the reference toolchain; RadioLib 8.0.0 is specified in the RF reference but the precise installed version was not independently confirmed in the latest Verify report.

## Physical functional checks

Run hardware checks relevant to changes, not merely because documentation changes. Use the actual production firmware and wait for jobs to finish before comparing estimates with physical behavior.

| Area | Functional check |
| --- | --- |
| Startup and local access | Verify `net`, `jobs`, Wi-Fi connection, mDNS, authenticated dashboard and logout. |
| Individual and master power | On/off physically responds; disabled lights receive no commands. |
| Individual and master brightness | +/- moves by native steps; slider applies one target on commit; 0% remains minimum brightness, not Off. |
| Individual temperature | Known brightness retains its estimate during ordinary normal-mode relative temperature changes; subsequent brightness control remains available. |
| Global temperature preference | Eligible lights change temperature while retaining known brightness; individual temperature does not change the preference. |
| Scenes | All six activate; excluded or omitted lights remain unchanged. Selection and Details clear when targets no longer match estimates. |
| Availability | Disable/re-enable leaves physical power unchanged, invalidates estimates and persists across restart. |
| Resync | Confirm brightness-only and full calibration, eligible-set exclusions, and no implicit power-on. Dismissing a dialog emits no command. |
| Desktop and mobile UI | Check loading, buttons, slider commit, popover/dialog, Settings, notifications, scrolling and responsive layout. |

Functional hardware checks were completed for individual and master controls, temperature preservation, all six scenes, availability including reboot persistence, Resync, local access and mobile use. Synthetic Chromium checks passed at 1,200, 390 and 320 px. These combine checks across the implemented features; they are not a claim that every suite or hardware scenario was rerun from scratch on the final production build.

## Known verification limitations

- Physical intermittent RF misses and occasional malformed startup Serial output have been observed. Their causes remain unresolved. Successful jobs describe local transmission, not lamp acknowledgment; a separate RF reliability investigation is not required for the current functional scope.
- On-air pulse timing, RF behavior under sustained network load, and long-duration physical reliability have not been instrumentally established.
- Real NVS power-loss behavior and device configuration-fault recovery over USB have not been physically verified. Host fault injection checks the implementation, not hardware storage guarantees.
- Full concurrent client stress, peak HTTP task/heap measurements, raw SDK header framing, physical session-deadline/credential races and DHCP address-change behavior are not comprehensively verified.
- Full integration ASan and standalone headless browser coverage have environment limitations described above.
- No formal accessibility conformance, RF compliance certification or universal browser-compatibility claim is made.

Document these as limitations, not mandatory immediate tasks. Preserve the distinction between confirmed results, simulations, assumptions and checks that were not run.

## Temporary files and source control

Keep temporary builds, scripts, browser captures and synthetic data outside tracked firmware files. Never copy credentials into screenshots or test artifacts. Stop preview servers and remove only scratch files created by the current task when no longer needed; retain intended deliverables. Use read-only Git commands for review and follow the repository's [contributor instructions](../AGENTS.md) for Git operations.
