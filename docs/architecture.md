# System architecture

Wavora runs entirely on an ESP32 connected to a CC1101 radio. The firmware serves the authenticated web dashboard and REST API, processes USB Serial commands, maintains lighting estimates and transmits RF commands. No separate frontend build, application server, database or cloud service is required.

## System overview

```mermaid
flowchart TD
    Browser[Web dashboard] --> HTTP[HTTP / REST API]
    Serial[USB Serial] --> Parser[Serial parser]
    HTTP --> Queue[Request scheduler]
    Parser --> Queue
    Queue --> Worker[Lighting worker]
    Worker --> Service[Command service]
    Service --> Planner[Lighting planner]
    Service --> State[Lighting state]
    Service --> TX[RF transmitter]
    TX --> Radio[CC1101]
    Radio -->|433 MHz RF| Lights[Physical lights]
    Worker --> Snapshot[Published snapshot and results]
    Snapshot --> HTTP
    Snapshot --> Parser
```

The web frontend uses embedded immutable HTML, CSS and JavaScript, served from the same origin as the C++ API. Networking and Serial run independently of lighting execution. USB is the firmware update path; OTA is not implemented.

## Firmware components

All production modules reside in [`firmware/wavora/`](../firmware/wavora/).

| Component | Responsibility |
| --- | --- |
| `wavora.ino`, `SerialLineParser` | Startup, Serial input and result reporting |
| `Actions`, `Devices`, `CommandResolver`, `RfProtocol` | Command definitions, stable device registry and RF bindings |
| `CommandService`, `LightingExecution` | Command, calibration, target, scene and preference execution |
| `LightingState` | Estimated lighting state and outcome transitions |
| `LightingPlanner` | Pure normalized target and relative step planning |
| `HouseholdConfig`, `Scenes` | Compile-time display names, room metadata and scene definitions |
| `LightingRequests`, `RequestScheduler`, `LightingWorker` | Typed requests, bounded FIFO, execution and snapshots |
| `DeviceSettings`, `DeviceSettingsNvs` | Persistent availability flags and configuration recovery |
| `RfPulseEncoder`, `RfTransmitter` | Waveform construction, RMT conversion and CC1101 transmission |
| `WifiManager`, `DiscoveryManager` | Station connectivity and mDNS |
| `AdminCredentials`, `AdminSerial`, `BrowserAuth`, `SessionEntropy` | Administrator provisioning, authentication and sessions |
| `HttpServer`, `RestRead`, `RestWrite` | HTTP lifecycle, routes and validated API requests |
| `BrowserPages`, `DashboardPage`, `DashboardScript` | Embedded browser interface |

See the [web architecture](web-architecture.md) and [RF reference](rf-reference.md) for their respective contracts.

## Device configuration

Stable `DeviceId` values and RF bindings are independent of display names and declaration order. The four devices use REST IDs `light-01` through `light-04` and Serial shortcuts `1` through `4`. The core registry defines capabilities and native ranges.

[`HouseholdConfig.h`](../firmware/wavora/HouseholdConfig.h) defines household display names, room metadata and scene targets. Room metadata is not exposed by REST. Labels and scene names are 1–48 UTF-8 bytes, without control characters or leading/trailing ASCII spaces. Configuration is validated at compile time. Changing names does not change RF destinations.

Scene identities, REST keys and catalog order remain stable. Scenes contain one to four unique devices; omitted devices remain unchanged. Brightness targets are integer percentages from 0 to 100. Empty scenes, invalid identities, duplicate entries and malformed targets are rejected.

## Estimated lighting state

`CommandService` owns a fixed-size RAM-only lighting model. Only the lighting worker accesses the live model. Other transports read published snapshots.

Power, mode, brightness and temperature begin unknown. Known native indices run from dimmest to brightest and warmest to coolest: 0–6 for the floor lamps and 0–10 for the strip. Each index is ordinal, not a calibrated light-output or Kelvin measurement.

| Outcome | Estimate transition |
| --- | --- |
| Successful ON/OFF | Estimate requested power; clear mode and both levels. |
| Successful relative brightness | Step a known valid index in established normal mode while estimated on. |
| Successful relative temperature in known normal-mode state | Step known temperature; preserve known valid brightness when both levels are known and power is estimated on. Unknown brightness stays unknown. |
| Native cycle, software preset or Night light | Discard both levels; mode follows the device-specific transition rules. |
| Pre-emission failure or unavailable radio | Preserve estimate. |
| Uncertain transmission | Invalidate the attempted device's entire estimate. |

Native floor-lamp cycle establishes estimated normal mode when estimated on. Strip cycle leaves mode unknown. Night light establishes estimated night mode when estimated on; a strip Warmer/Cooler exits estimated night mode without inferring temperature or retaining brightness. Non-power actions do not infer power. Relative temperature outside the established known normal-mode prerequisites invalidates brightness.

Known levels clamp at endpoints. Calibration establishes unknown native indices. Original remotes, missed RF transmissions and lamp restarts may make estimates stale. Neither successful transmission nor a completed job constitutes physical acknowledgment.

## Normalized targets and relative plans

`LightingPlanner` is pure C++11 and does not perform RF or mutate state. For a device with `N` levels, let `span = N - 1`. Using integer arithmetic:

```text
native = (percent * span + 50) / 100
percent = (100 * native + span / 2) / span
```

Mappings round to the nearest integer, with exact halves rounded upward. Valid percentages are 0–100, valid level counts are 2–255, and valid indices are 0–span. Invalid values leave the output unchanged. Native indices round-trip through their canonical percentages for the installed 7- and 11-level devices.

Brightness 0% is minimum brightness, not Off. Temperature 0% is warmest and 100% is coolest. Both dimensions are quantized.

A target requires supported relative control, estimated power on, estimated normal mode and a known valid index in the requested dimension. Already-matching targets send nothing. Ready plans use Brighter/Dimmer or Cooler/Warmer for the absolute native index difference (up to six or ten sends). Replan after each successful send; each step must progress toward the same target.

## Individual calibration and target execution

Resync uses the existing explicit calibration operation and never intentionally changes power.

- **Brightness only:** requires estimated power on and normal mode; sends N − 1 Dimmer commands to establish minimum brightness: six for floor lamps and ten for the LED strip, regardless of the starting brightness estimate.
- **Brightness and temperature:** requires estimated power on; establishes normal mode if necessary (Cycle for floor lamps, Warmer for the strip), homes temperature with Warmer steps, then homes brightness with Dimmer steps.

Each homing phase establishes native index zero only after all required sends succeed. Full calibration uses at most 13 sends per floor lamp or 21 for the strip; brightness-only calibration and individual targets use at most six or ten. A 150 ms gap between sends applies outside RF pulse loops.

A failed send stops the operation. Pre-emission failure preserves the immediately preceding estimate, including completed phases; a partially completed homing phase does not establish an endpoint. Uncertain transmission invalidates the attempted lamp. No automatic retry or rollback occurs.

## Selected-device global targets

Selections are request-scoped, not stored as persistent groups. Unselected and disabled devices are excluded. Estimated-off and unknown-power devices are skipped. Each eligible device is preflighted before any RF begins; a refusal aborts the batch. The worker completes each lamp in registry order, retaining completed, failed and unattempted results if interrupted.

- **Master power:** explicit All on/off addresses every enabled light without applying level-control eligibility filters.
- **Master brightness slider:** submits one normalized brightness target for eligible enabled, estimated-on, normal-mode lights with known brightness and supported relative control.
- **Master brightness +/-:** steps each eligible light by one native level using serialized individual jobs. Endpoint devices are skipped.
- **Global Resync:** explicitly confirms eligible devices, then runs existing individual calibration jobs sequentially; it never adds newly eligible lamps after confirmation.

An enabled estimated-on light without required mode or level estimates blocks the corresponding master level action and exposes Resync required. Off, disabled and unknown-power lights are not implicitly powered on. When master brightness levels differ, the slider represents the average of included estimates, not a common measured level.

The dashboard revalidates prerequisites during sequential operations and stops on failure, uncertainty, loss of reliable state, restart or session loss. It does not replay uncertain mutations. Serial `a+` and `a-` use the existing all-enabled command path rather than the dashboard's estimated-on filter.

A selected target batch uses at most 28 sends across the four lamps, with at most 4.05 seconds of pacing plus RF and execution overhead.

## Fixed lighting scenes

| Scene | Corner Right | Corner Left | Spiral Lamp | LED Strip |
| --- | ---: | ---: | ---: | ---: |
| Cozy | 75% | 75% | 50% | Off |
| Movie | Off | Off | Off | 50% |
| Gaming | 75% | 75% | Off | 75% |
| Hangout | 100% | 100% | 50% | 50% |
| Late Night | 30% | 30% | Off | Off |
| Ambient | Off | Off | 30% | 30% |

Scenes define independent power and brightness targets. Temperature comes from the global preference at execution time. Omitted and disabled lights are unchanged. Explicit Off is distinct from `On(device, 0)`.

Activation authorizes power changes and necessary calibration for included enabled devices. The worker validates targets, then completes each lamp in registry order. Already-matching estimates can be skipped. A lit target powers on if needed, establishes normal mode and known temperature if needed, sets temperature, homes brightness only if unknown, and sets brightness. Off needs no calibration. Failure stops execution without rollback or replay.

The default table permits conservative bounds of 84 sends at Warm or 112 across all preferences with insufficient estimates. These bounds are not measured completion times. Actual duration depends on initial estimates, targets, RF and scheduling.

## Independent temperature preferences

Warm (0%), Neutral (50%) and Cool (100%) map to native indices 0/3/6 on floor lamps and 0/5/10 on the strip. The RAM preference defaults to Warm at restart without transmitting. It is a target for future scenes, not a statement about every lamp's physical temperature.

Changing the preference never powers on lights. Off, unknown-power, unselected and disabled lights are skipped. Preflight checks every eligible lamp; a lamp already at target needs no brightness estimate. Other eligible lamps require known normal mode and valid brightness and temperature. The service snapshots native brightness, sets temperature, and homes/restores brightness only if its estimate becomes unknown. Ordinary successful relative temperature commands from known normal-mode state avoid that fallback.

Successful operations and valid no-ops update the preference. Failure retains the previous preference even if earlier lamps changed. Individual temperature adjustments do not change it. Per-request exclusions do not change future scene membership. A known-brightness preference update uses at most 28 sends; the conservative fallback is 84.

## Request scheduling and execution isolation

Serial and HTTP share a fixed-capacity FIFO with four pending requests and one active request. One FreeRTOS lighting worker owns the radio and live command state. It executes requests completely in FIFO order without interleaving.

- Valid accepted requests receive nonzero increasing 32-bit sequence IDs; exhaustion rejects further admission rather than reusing IDs.
- Invalid or full submissions are rejected without RF. Valid no-ops complete; execution refusal or interruption fails.
- Serial has four retained, consumable result slots. A full Serial mailbox can block the FIFO head.
- HTTP has separate four-entry terminal history. Results expire 120 seconds after completion or are evicted oldest-first when capacity is needed. Eight recent removal IDs distinguish expired/evicted from unknown jobs. Lookup does not consume results, and abandoned HTTP results do not add backpressure.
- HTTP job identity combines a boot-random 64-bit epoch with the sequence ID. An unavailable/all-zero epoch blocks HTTP admission without disabling Serial.
- A statically backed mutex protects short scheduler and snapshot operations. No RF, pacing, Serial or socket I/O occurs under it. Outcomes and complete state snapshots are published atomically at job completion.

The worker uses an 8,192-byte stack, priority 1 and, on dual-core boards, affinity opposite the Arduino loop. Wake-up uses task notifications. Startup emits no lighting commands. A worker or mutex startup failure rejects mutations while queries remain available. A latched radio fault prevents transmission.

`jobs` reports worker health, active/pending requests, retained results and sampled memory diagnostics; `state 1` (or another device selector `1`–`4`) and `temp` read the latest published snapshot, which can precede completion of an active request. UART overflow remains possible independently of request capacity. No cancellation, automatic retry, coalescing, rollback or priority queue is provided.

## Persistent device availability

Availability is stored in the NVS namespace `wavora-devices`, separate from administrator credentials in `wavora-admin`. The version-1 four-byte record is keyed by stable device ordinals. A missing record defaults to all devices enabled, without a boot-time write.

Disabling or re-enabling a device persists availability, invalidates its estimates and sends no RF. Disabled lights are skipped by group operations, scenes, selected targets, preference changes and calibration; direct lighting requests for disabled devices are rejected. All-disabled operations can complete without transmitting.

An ambiguous NVS write, commit or read-back, or a corrupt/unreadable/unsupported record, latches a configuration fault. RF is blocked, including pending jobs, and the requested policy is not presented as persisted. No automatic storage erase or retry occurs. A confirmed unchanged write preserves the previous policy. On restart the persisted record is reloaded and validated; the in-memory fault latch itself is not persistent.

Recovery is USB Serial only: `devices recover confirm` persists an all-disabled record, invalidates estimates and sends no RF. Re-enable intended devices explicitly. Reads remain available during a configuration fault. Until initialization publishes settings, availability is reported as unavailable. Radio faults and configuration faults remain distinct.

## Networking and local access

`WifiManager` runs in the Arduino loop. Missing/empty Wi-Fi configuration disables networking without disabling Serial control. Omitting the secrets header or a definition also removes the networking includes at preprocessing time.

Station credentials are configured in RAM; the private firmware build contains the configured secrets. A connection attempt has a 15-second deadline covering startup, association and IPv4 acquisition. Following confirmed shutdown, reconnect backoff is 2, 4, 8, 16, 32 then 60 seconds. Successful IPv4 acquisition resets backoff. If shutdown fails, automatic recovery halts for that boot rather than overlapping attempts.

`DiscoveryManager` registers `wavora.local` for the observed station IPv4. It stops discovery on link loss or address change; a failed registration is retried after five seconds while IPv4 is present. Local registration is not proof of client resolution or hostname uniqueness.

The HTTP server serves the same-origin authenticated dashboard and API on the trusted LAN. Numeric IPv4 is a diagnostic address, not an additional authenticated origin. HTTP is unencrypted. See [web architecture](web-architecture.md) for the server, sessions, endpoint contracts and resource configuration.

## RF execution and fault handling

The single worker owns RF transmission. ESP32 RMT generates the encoded waveform at a 1 MHz tick; protocol frequencies, repetitions, pulse timings, pins, transmit guard and radio configuration are defined in the [RF reference](rf-reference.md). Each send uses five RF frames; multi-step lighting operations use 150 ms inter-send pacing.

GPIO4 transfers to RMT after the existing 10 ms guard. Failed RMT initialization or deinitialization latches transmission off to prevent unsafe further GPIO operations when ownership cannot be established. A successful local send does not confirm lamp reception. Failed or uncertain actions are not automatically replayed. For diagnostics and recovery, see [radio recovery](radio-recovery.md).

## Verification

See [testing](testing.md) for regression commands, production build measurements, hardware verification and known limitations. Host simulations validate logic and waveform encoding but do not establish actual RF timing, lamp acknowledgment or long-duration physical reliability.
