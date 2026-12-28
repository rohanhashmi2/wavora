# Approved architecture and milestones

Wavora is a standalone application hosted by the existing ESP32/CC1101 controller. The authenticated dashboard reads lighting estimates and submits power, fixed scenes, lighting levels, master brightness, temperature preference, device availability and explicitly confirmed Resync. Keep the existing Arduino toolchain; PlatformIO may be adopted only after proving compatible RadioLib 8.0.0 / Arduino ESP32 4.0.0 builds and RF parity.

## Standalone runtime
- Use vanilla HTML, CSS and JavaScript. The Arduino sketch embeds the assets as immutable strings and serves them alongside the C++ REST API from the same origin. No separate frontend build, package manager or asset partition is required.
- NVS stores small persistent configuration separately from assets. USB remains the firmware update path; OTA is not part of this phase.
- Use `http://wavora.local` for V1 on the owner's trusted LAN via mDNS. The ESP32's LAN IP remains a diagnostic fallback, not an additional authenticated origin. A phone or computer can open the dashboard in a browser, with no separate application server, cloud, or database at runtime.

## Target repository
```text
wavora/
  AGENTS.md
  .cursor/skills/wavora-ui/SKILL.md
  README.md
  .gitignore
  docs/
    rf-reference.md
    architecture.md
    design-system.md
    handoff.md
  firmware/
    legacy/            # actual verified controller snapshot
    wavora/            # modular Arduino firmware and embedded frontend assets
    tests/             # host-side firmware checks
  tools/
    frequency-scanner/ # actual working .ino + matching parent directory
    pulse-capture/     # actual working .ino + matching parent directory
  .github/workflows/   # CI as commands become real
```

## Boundaries
- Firmware: radio driver, protocol encoder, device/command registry, serialized TX service, and Serial adapter. Separate pure frame logic from RMT symbol conversion and hardware functions so native tests can inspect frame construction. Retain the proven five repetitions, frequencies, output power, pins, gaps, and 10 ms guard. GPIO4 is handed to RMT only after that guard; a failed `rmtInit()` or `rmtDeinit()` latches TX off without further GPIO operations.
- Device configuration: stable IDs and RF bindings live in the core registry; household display names, rooms and scene targets live in the compile-time sketch configuration. Room metadata is not exposed over REST. Separate configuration from estimated runtime state; start unknown after restart rather than trusting old physical state.
- State/sync: use the owner-observed 7/11-level counts and endpoint clamping. A successful send means the requested waveform was emitted, not that a lamp changed state. Keep states estimated or unknown unless there is actual feedback. Resync must be user initiated; calibration requires estimated power on and never changes power deliberately.
- API: see the [implemented contract](web-architecture.md#implemented-4c3b-read-only-rest-contract). No editable names or room API. The dashboard reads catalog, estimates, scenes, health and queue status and uses existing typed REST endpoints, including selected `/targets` for master absolute brightness, per-device brighter/dimmer actions for master relative steps, and per-device calibrations for Resync. One request loop tracks admitted jobs without automatic replay; global Resync and master relative brightness require no batch endpoint.
- UI: retain the [design system](design-system.md), including the approved accordion layout, warm amber theme and independent lamp controls. Fixed scenes assign separate power and brightness targets; temperature is a separate preference. The labeled host fixture shares the production dashboard's interface and never enters the firmware asset.

## Estimated lighting state

Milestone 3A adds typed device capabilities and a fixed-size, RAM-only estimate for each stable `DeviceId`. `CommandService` owns the model and exposes `estimatedState(id)` as a read-only view (`nullptr` for an invalid ID). Only the worker queries that live view; Serial reads published copies. The display name, registry order, and strip's next software cycle preset are not physical state.

All fields start unknown. Known native indices are zero-based: dimmest to brightest and warmest to coolest, `0–6` for the floor lamps and `0–10` for the strip. Index zero is not off. Indices are ordinal, not calibrated light output or Kelvin. The strip's verified preset commands are listed separately from its native levels.

- **Sent ON/OFF:** estimate the requested power and clear brightness, temperature, and mode; retention across power commands is not assumed.
- **Sent relative adjustment:** step a known in-range index only when estimated on and in normal mode. Model arithmetic clamps at the endpoints; it does not establish physical saturation. Temperature changes discard brightness because the resulting level is not established. A temperature adjustment on an estimated-on strip marks normal mode based on the observed exit from night mode, but does not infer a temperature index.
- **Sent cycle or night:** discard both levels. Native cycle on an estimated-on floor lamp establishes estimated normal mode using the owner's observation that cycling exits night mode. Strip cycle still leaves mode unknown. Night marks an estimated-on lamp as night without choosing a color. Non-power commands do not infer a power change.
- **Pre-emission failure or unavailable:** preserve the estimate. **Uncertain:** invalidate the entire attempted lamp's estimate. Groups apply outcomes per attempted lamp; unattempted lamps keep their prior state.

Only the explicit calibration sequence below can establish unknown native levels. The original handheld remotes, missed packets, or lamp restarts can make estimates stale. None of these states represent lamp acknowledgment.

## Normalized targets and relative plans

Milestone 3B adds a pure C++11 `LightingPlanner`, not an execution path. For a capability with `N` levels, let `span = N - 1`. An integer percentage `p` maps to `(p * span + 50) / 100`; a native index `i` maps back to `(100 * i + span / 2) / span`. All divisions are integer divisions. Both mappings round to the nearest integer, with exact halves rounded toward the higher value. They reject percentages outside `0–100`, indices outside `0–(N - 1)`, and counts outside `2–255`, without changing the output. The installed devices have 7 or 11 levels, and every native index for those counts round-trips through its canonical percentage. Arbitrary percentages are quantized, and larger hypothetical counts need not round-trip through integer percentages.

Brightness 0% means minimum brightness, not power off; 100% means maximum. Temperature 0% means warmest; 100% means coolest. Neither percentage represents measured lumens, calibrated Kelvin, or uniform physical increments.

`planLightingTarget(capabilities, estimate, dimension, percent)` returns a status, mapped target, relative action, and invocation count. It rejects invalid dimensions, percentages, or counts first, then unsupported relative control. Valid supported requests require estimated power on, estimated normal mode, and a known in-range index, in that order. Out-of-range estimates are treated as unknown. Only a ready plan carries an action and a nonzero count. An already-at-target result carries zero commands; invalid and unsupported requests have no mapped target in the result.

Increasing brightness selects `Brighter`, decreasing selects `Dimmer`; increasing the temperature index selects `Cooler`, decreasing selects `Warmer`. The count is the absolute index difference, at most six or ten invocations for the installed lamps. It is not the five RF frame repetitions within each existing send. This module never executes a plan or mutates its input state, and it does not power on, exit night mode, calibrate, or retry.

A plan describes one dimension from one snapshot. Do not combine precomputed temperature and brightness plans: a temperature change invalidates brightness, consistent with the owner-observed Spiral behavior.

## Individual calibration and target execution

3C routes individual developer requests through the same `CommandService` as single RF commands. `calibrate(id, kind)` requires estimated power on. Full calibration enters normal mode if needed with native `Cycle` for floor lamps or `Warmer` for the strip. It then sends `temperatureLevels - 1` `Warmer` commands, followed by `brightnessLevels - 1` `Dimmer` commands. Brightness-only calibration requires estimated normal mode and never sends a temperature command. A phase commits native index zero only after every required send succeeds.

`executeTarget(id, dimension, percent)` plans from the current estimate and checks the updated plan after every successful send. A plan must progress by one step toward the same target; a non-ready or already-at-target request emits nothing. Unknown levels require explicit calibration. No retries occur. A failure before emission preserves the immediately preceding estimate, including completed calibration phases. A phase interrupted after progress does not establish a new endpoint; an uncertain send invalidates that lamp's estimates even if an earlier phase had completed.

Full calibration uses at most **13 sends per floor lamp** or **21 for the strip**. Brightness-only calibration and a single target use at most **6 or 10**. A named **150 ms** gap is applied between sends, outside RF pulse loops. It worked during the [owner's 3C functional checks](handoff.md#owner-hardware-verification), but those checks do not prove long-duration reliability. For full calibration the single worker spends up to 1.8 s or 3.0 s on pacing alone, plus the time for synchronous sends and any failure cleanup.

## Selected-device global targets

3D adds a one-byte, request-scoped `DeviceSelection` keyed by stable IDs and a fixed-size batch result. No selection is stored after a request. Unselected lamps are neither inspected for eligibility nor touched; selected lamps that are estimated off or have unknown power are explicitly skipped. Every estimated-on lamp is preflighted for the requested dimension before RF starts. A refusal aborts the entire batch, while already-at-target devices are reported as no-ops.

Ready devices run in registry order (right, left, Spiral, strip) through the individual executor and its per-step replanning. On the first failure, completed results and the failed device's successful-send count are retained; later ready devices are reported as not attempted. No automatic calibration, power change, retry, or rollback. Temperature changes still invalidate brightness estimates for the lamps that receive them. Master `a1`/`a0` do not use selection or eligibility filtering.

The dashboard master Brightness slider uses this selected-target path with explicit eligible IDs: enabled, estimated on, normal mode, relative brightness support and a known native brightness. Disabled, estimated-off and unknown-power lamps are omitted and never powered on. If an enabled estimated-on lamp lacks normal mode or a known brightness, the dashboard blocks the master brightness action and shows **Resync required**. Zero percent remains minimum brightness. Serial `a+` and `a-` still use `executeAll`, which preflights every enabled lamp and does not apply the dashboard's estimated-on eligibility filter.

A batch can send at most **28 commands** (6 + 6 + 6 + 10), each still using five RF frames. The 150 ms pacing also applies between sending devices, for at most **4.05 s of pacing** plus synchronous RF, radio operations and any failure cleanup. The [owner's 3D functional checks](handoff.md#milestone-3d-verification-closeout) do not establish measured RF timing, actual light levels, or lamp acknowledgment. Intermittent startup Serial corruption remains unresolved.

Sequential execution is intentional: one lamp finishes its target before the next begins. Interleaving individual adjustments across lamps could make future scene transitions look more coordinated while retaining serialized RF sends. 3D does not implement interleaving.

## Fixed lighting scenes

3E.1 implements the approved fixed scenes. Percentages use the existing native-level mapping. OFF is a power target, not 0% brightness. All four lamps remain independently controllable after activation. The default household targets below are declared in [`HouseholdConfig.h`](../firmware/wavora/HouseholdConfig.h) with `On`/`Off` and lowered into the existing bounded scene table. Each scene may name one to four devices. An omitted device is left unchanged: activation sends it no RF, calibration, power, or temperature commands, does not mutate its estimates, and does not add a result entry. Explicit `Off` still powers that device off. `On(device, 0)` still means minimum brightness.

| Scene | Light01 | Light02 | Light03 | Light04 |
|---|---:|---:|---:|---:|
| Cozy | 75% | 75% | 50% | OFF |
| Movie | OFF | OFF | OFF | 50% |
| Gaming | 75% | 75% | OFF | 75% |
| Hangout | 100% | 100% | 50% | 50% |
| Late Night | 30% | 30% | OFF | OFF |
| Ambient | OFF | OFF | 30% | 30% |

Temperature is not part of a scene definition. Scene activation uses the [current temperature preference](#independent-temperature-preferences) for its lit targets, regardless of earlier request exclusions. Activating a scene does not change the stored preference. The [4C.3D.3A closeout](handoff.md#4c3d3a-hardware-closeout) records the owner's physical check of these six default scenes on production RMT firmware. That check is owner-reported hardware verification, not instrumented RF measurement or lamp acknowledgment.

Activation authorizes power changes and any necessary calibration for included devices only. It validates the scene and included device targets before sending, then finishes each included lamp in registry order. An already-matching estimate is skipped. For a lit target, it powers on only if not estimated on, enters normal mode and homes temperature only if needed, sets temperature, then homes brightness only if its estimate is unknown and sets the brightness target. Homing uses the existing calibration steps and can visibly pass through warmest temperature and minimum brightness. OFF targets require no calibration. A failure stops the sequence; reports distinguish completed, failed, skipped, and unattempted lamps. There is no replay, rollback, or interleaving.

The approved table allows at most **84 sends for default Warm** or **112 sends across all preferences** (both worst cases are Hangout with insufficient estimates). A powered-on target uses at most `2 + 2 × (temperatureLevels − 1) + (brightnessLevels − 1) + targetBrightnessIndex` sends across preferences, including possible power-on and mode entry. An OFF target uses at most one. The existing five-frame transmissions remain unchanged, with **150 ms** between successive sends, including between lamps. Worst-case pacing alone is **12.45 s Warm** or **16.65 s across preferences**; adding the requested RF timings and transmit guards gives a conservative estimate of about **39 s** or **52 s**, respectively, before radio-operation and scheduling overhead. These are not measured wall-clock limits. Stale estimates can cause an incorrect skip or endpoint; completion is not lamp acknowledgment.

## Independent temperature preferences

3E.2 keeps **Warm (0%)**, **Neutral (50%)**, or **Cool (100%)** in `CommandService` RAM. The mapped temperature indices are **0/3/6** on floor lamps and **0/5/10** on the strip. Restart chooses Warm without transmitting. The preference is a target for future scenes, not an estimate of what every lamp is doing. Only successful requests and valid no-ops (including no eligible lamps) change it. Rejection or interruption keeps the prior preference even when some lamps already changed.

`setTemperaturePreference` accepts a request-scoped `DeviceSelection`. It skips off and unknown-power lamps and never sends power commands. Preflight checks each eligible lamp before sending anything. A lamp already at the target sends nothing and needs no brightness estimate. Every other eligible lamp needs normal mode and known in-range temperature and brightness. The service snapshots native brightness for each such lamp and checks that the normalized planner round-trips exactly to that index. It then completes one lamp at a time: set temperature, home brightness if invalidated, and restore the saved native brightness, including any manual adjustments. No scene brightness values are used. The existing command service handles each send; a failure stops the sequence without retry, rollback, or interleaving. Exclusions affect only this request.

The worst case is **84 sends**: up to `temperatureLevels − 1` for the change, then up to `2 × (brightnessLevels − 1)` to home and restore per lamp. At **150 ms** between sends, pacing alone takes up to **12.45 s**. Including requested RF timings and transmit guards gives roughly **39 s** before radio-operation and scheduling overhead, not a measured wall-clock limit. Brightness may visibly drop to minimum during homing, and a failed restoration can leave it changed or unknown. Check per-lamp estimates and [recover explicitly](radio-recovery.md#temperature-preferences) before attempting another change. No lamp acknowledgment or physical matching is inferred.

## Milestone 4A — Request scheduling and execution isolation

Serial submits all lighting mutations to the bounded scheduler. The worker executes one complete lighting operation at a time; it does not interleave requests or lights. UART buffering is separate: input may still be lost on overflow, and only an admission message with a request ID confirms acceptance.

### 4A.1 — Typed requests and bounded scheduling

`LightingRequest` covers individual actions, master power and other supported all-device actions, calibration, individual and selected-device targets, scenes, and temperature preferences. `RequestScheduler` validates request structure on submission, without reading lamp state. A worker calls `startNext`, passes the returned request once to the synchronous `executeLightingRequest` adapter, then calls `finish` with the same ID and typed outcome. The adapter delegates to the existing `CommandService`; prerequisites and the current temperature preference for scenes are evaluated at execution time.

- **Admission:** invalid and full requests are explicitly rejected without an ID or RF. Accepted requests get an increasing nonzero 32-bit ID, unique within this scheduler instance. IDs are not reused: exhaustion rejects further admission instead of wrapping. They are not persistent or globally unique.
- **Execution:** a four-entry pending ring preserves FIFO order across wraparound. Only one request can be `Executing`; an accepted request starts `Pending` and finishes `Completed` or `Failed`. Valid no-ops complete; execution-time refusal or interruption fails. Neither state represents lamp acknowledgment.
- **Results:** four fixed result slots retain both successes and failures until a caller consumes the result by ID. Starting a request reserves a slot; if all slots are occupied, `startNext` reports `ResultsFull` and leaves pending work in order. Up to eight requests can be outstanding, including completed but unconsumed results. `consume` copies and removes a terminal result; a consumed or absent ID reports `Unknown`. If consumers stop draining results, execution can stall by design. There is no eviction, retry, cancellation, coalescing, superseding, or priority.
- **Payloads and memory:** the result keeps the command, sequence, selected batch, or scene outcome unchanged, including partial completion and uncertain RF errors. Legacy group outcomes keep their ordered service reports; missing device reports mean not attempted. The scheduler uses four pending records, four result records (each with request context and its completion-time preference), and one active request record. The worker holds its claimed request and outcome separately. Scheduler storage does not allocate on the heap. Host sizes are recorded in the handoff; ESP32 layout may differ.

The bullets above describe the original Serial-only contract. In 4C.3A, Serial keeps its existing mailbox and output while sharing the same pending ring and active slot with explicitly tagged HTTP jobs:

- **Shared FIFO:** four pending jobs across both origins, one active, one RF worker. A full Serial mailbox can still block a Serial head; HTTP jobs behind it cannot jump the queue. An HTTP head does not need a Serial result slot.
- **Separate HTTP history:** the worker publishes terminal results, including the original detailed outcome and completion-time preference, in a four-entry ring. It prunes results at 120 seconds from completion (monotonic ESP timer) on lookup or HTTP completion, then evicts the oldest terminal result if the ring is still full. Eight recent-removal IDs distinguish expired/evicted jobs from unknown jobs until overwritten. Pending and executing jobs never age out. HTTP lookup does not consume any result, and abandoned HTTP jobs do not add backpressure.
- **Identity and publication:** the HTTP identity combines a boot-random 64-bit epoch with the scheduler's non-reusing, nonzero 32-bit sequence. ESP32 samples the epoch before starting networking or RF, with the documented SAR entropy source briefly enabled; an all-zero epoch disables HTTP admission without disabling Serial. IDs are not credentials. The worker copies HTTP job information and the latest published lighting snapshot under one mutex; terminal outcomes can predate that snapshot. No socket I/O runs under this lock.

4A.1 is complete. The [verification closeout](handoff.md#milestone-4a1-verification-closeout) separates host scheduler tests from the owner's Arduino IDE Verify and hardware regression of the then-synchronous Serial path.

### 4A.2 — ESP32 worker and asynchronous Serial integration

- **Ownership:** the Arduino loop is the sole Serial producer and result reader. One worker initializes and owns the radio, owns `CommandService`, and calls the adapter once per claim. Starting the worker sends no lighting commands. There is no fallback dispatch path. Future HTTP needs its own admission/result ownership design.
- **Synchronization:** a statically backed FreeRTOS mutex protects short scheduler and snapshot operations. The worker releases it before initialization, RF, pacing, or lighting execution. It publishes the outcome and a complete device/preference snapshot atomically at job end, including on failure. `state` and `temp` read that copy and identify the last finished request and any active request. No Serial I/O runs under the lock.
- **Wake-up and result delivery:** accepted submissions and result consumption notify the worker. It tries to claim before waiting on a counting task notification, so a wake-up arriving between claim and wait is retained. The Serial loop automatically drains up to four results in FIFO order before reading at most 16 bytes or one line. The four pending slots reject overflow explicitly; four retained results can pause claiming until a slot is freed. A result is removed once copied for printing; Serial provides no durable result history.
- **Target configuration:** ESP32 core 4.0.0 provides byte-based task stack and high-water APIs. The worker allocates an **8,192-byte stack** and FreeRTOS task control block at startup, at **priority 1**, matching Arduino's loop priority. On a dual-core board it is pinned opposite the Arduino setup/loop core to keep input off the RF core; otherwise it runs without explicit affinity. No watchdog settings change. Scheduler, snapshot, and mutex storage are static. `jobs` reports startup and current free heap, last sampled worker stack minimum free (startup and job boundaries), worker health, and queue status; it is not a continuous liveness monitor. The [owner's pre-Wi-Fi measurements](handoff.md#milestone-4a2-verification-closeout) recorded **5,772 bytes** minimum unused worker stack and no observed net heap loss across sampled tests. These measurements do not establish headroom under Wi-Fi load or physical RF timing.
- **Faults and limits:** task or mutex creation failure rejects mutations while keeping queries available. Radio initialization failure is logged and shown in `jobs`; the worker still evaluates requests, but the existing radio latch prevents transmission. Engine failures affect the current request; separate accepted jobs still run in FIFO order. There is no retry, cancellation, rollback, coalescing, superseding, reordering, or active interruption. UART overflow and blocking Serial output remain possible.

## Milestone 4B.1 — Station Wi-Fi and network diagnostics

`WifiManager` runs in the Arduino loop, outside the lighting worker. With no complete [local configuration](../README.md#optional-home-wi-fi), the station is not initialized. A configured build selects RAM-only credential storage before enabling station mode and disables configurable SDK auto-reconnect. It polls for station readiness, starts one explicit connection, then polls for IPv4. A **15-second** deadline covers station startup, association, and IP acquisition. Failure, timeout, or observed link loss ends the attempt and requests Wi-Fi shutdown. 4B.1 did not schedule another attempt. ESP32 core 4.0.0 can issue one internal retry on its first disconnect even with auto-reconnect disabled; Wavora does not extend its deadline for it.

The loop does not wait for association or DHCP. Individual core calls to configure, start, or stop Wi-Fi still execute synchronously. `net` reads the last polled state and current address/signal when connected, plus free heap before Wi-Fi startup and at query time. It does not enqueue a lighting request, print credentials, or change the connection. Credentials exist in the private build artifacts; the core does not persist the station configuration in NVS.

The [4A.2 worker](#4a2--esp32-worker-and-asynchronous-serial-integration) remains the sole RF owner, typically pinned to Core 0 on the DOIT board. The Arduino/ESP-IDF Wi-Fi stack creates its own tasks, buffers and interrupts; Core 0 radio activity can preempt the lighting worker and introduce pulse jitter even though RF code and mock traces did not change. Compare memory and actual RF timing with Wi-Fi disabled, connecting and connected before assuming equivalent physical behavior. No Web or LAN-facing service is started.

In the [owner's 4B.1 checks](handoff.md#milestone-4b1-verification-closeout), Serial lighting remained usable during connection attempts, while connected, and after link loss. Restoring the router did not trigger a reconnect; restarting the ESP32 restored connectivity. Connected free heap was approximately **226 KB**, and the lowest sampled unused worker stack was **5,596 bytes**. These measurements do not establish leak-free operation, long-term reliability, or RF pulse timing.

## Milestone 4B.2 — Automatic Wi-Fi reconnection and recovery

The same loop-owned manager waits **2, 4, 8, 16, 32, then 60 seconds** after confirmed Wi-Fi shutdown before starting successive retries; later retries stay at 60 seconds. Each attempt gets its own **15-second** startup-through-IPv4 deadline. Unsigned elapsed-time calculations handle `millis()` rollover. The manager ignores connection events during backoff, waits for the restarted interface and its STA start status, then requires live station association and IPv4 bits as well as `WL_CONNECTED` before treating an attempt as successful. A successful attempt resets the retry count and delay.

The off/on cycle deliberately separates connections and avoids retaining a pending association or SDK first-disconnect retry into the next attempt. Full driver teardown and reinitialization may briefly occupy the Arduino loop and churn allocations; they are not assumed free. A failed shutdown latches Wi-Fi recovery off for that boot rather than risking overlap. `net` reports the last terminal reason during backoff, retry count, and countdown; it does not initiate a connection. There is no application network task, automatic board reset, or lighting command associated with recovery. The [4B.2 handoff](handoff.md#milestone-4b2--automatic-wi-fi-reconnection-and-recovery) tracks heap, stack, and Core 0 timing verification.

In the [owner's 4B.2 checks](handoff.md#milestone-4b2-verification-closeout), lighting commands completed during reconnection, IPv4 returned without an ESP32 reset, and the worker and queue returned to idle after a subsequent scene. The lowest observed unused worker stack was **5,596 bytes**. Physical stress tests, RF timing, and the other [deferred checks](handoff.md#deferred-integration-checks) remain open.

## Milestone 4B.3 — Local network discovery via mDNS

The loop-owned `WifiManager` passes the observed station IPv4 to `DiscoveryManager` once the existing connection checks pass. An absent or zero address leaves discovery inactive. On a new nonzero address it starts the built-in ESPmDNS responder as `wavora`; a stable address does not trigger another start. On observed IPv4 change, it stops the old responder before starting again. On observed link loss, it stops discovery before asking the Wi-Fi driver to shut down, including on the failed-shutdown path. A fresh station connection can register again.

The installed ESP32 Arduino core 4.0.0 implements `MDNS.begin()` as initialization followed by hostname setup, either of which can fail. The manager calls `MDNS.end()` to clean up a potentially partial start, then waits **5 seconds** between attempts while IPv4 remains present (wrap-safe). This does not affect Wi-Fi retry counters or deadlines. The loop never waits for a client to discover the address. ESPmDNS calls themselves are synchronous and use SDK-side tasks, sockets, and allocations; there is no new Wavora task or interaction with the lighting worker. The firmware does not start HTTP or publish service records.

`net` reports the latest observable status: inactive, available (registered locally for that address), or failed (waiting to retry). Link events, mDNS probing and client caches are asynchronous; the report does not verify name uniqueness, current cache contents, or remote resolution. Wavora does not detect or rename duplicate hostnames. Use the numeric IP if resolution is ambiguous or blocked. See the [4B.3 handoff](handoff.md#milestone-4b3--local-network-discovery-via-mdns) for footprint, limitations, and owner checks.

With the secrets header or either definition absent, preprocessing omits the Wi-Fi and ESPmDNS includes. Legacy headers with an empty string value still disable networking at runtime, but Arduino can retain library code: its library resolver sees the includes before the compiler can fold the empty-string test. Omit the header or leave a definition commented out for an offline build without networking libraries.

The [owner's 4B.3 verification](handoff.md#milestone-4b3-verification-closeout) confirmed configured Arduino IDE Verify and macOS resolution of the same IPv4 shown by `net`, with a reported TTL of 120 seconds. Cozy completed with discovery active. These checks do not establish discovery recovery after a reconnect or DHCP address change.

## Authenticated local access

The future web interface and REST API must authenticate one administrator with username `admin` and a generated access key. Enforce authorization on the server for every protected endpoint, including reads of private state and all mutations; hiding controls in the browser is not authorization. Limit unauthenticated routes to what is needed to sign in, and reject unauthorized mutations before queue admission.

- **Credentials:** Use a unique device-generated 256-bit access key, not a human-chosen password or shared default. Store only its SHA-256 verifier and record metadata; compare with the SDK's constant-time function. Keep keys, verifiers and session tokens out of logs, source control and frontend assets. Initial issuance, rotation and recovery are physical USB operations.
- **Sessions and requests:** Issue fresh, unpredictable sessions after login. Define idle and absolute expiration, invalidate sessions server-side on logout and credential changes, and clear the client cookie on logout. Use host-only `HttpOnly` and `SameSite` cookies; `Secure` cookies require HTTPS and are unavailable on the V1 HTTP origin. Validate `Host` and `Origin`, enforce CSRF protection for browser mutations, and bound request sizes and parsing work.
- **Login attempts:** Rate-limit failed sign-ins on the device, with bounded tracking and a way for the owner to regain access without a permanent lockout.
- **Trusted LAN and HTTP:** The owner selected ESP-IDF HTTP for V1, with HTTPS optional later. No port forwarding or public internet exposure. mDNS provides discovery, not authentication or isolation. HTTP credentials, session tokens, and requests are unencrypted and can be observed or modified by an on-path party; these controls do not make HTTP equivalent to HTTPS. Wi-Fi password rotation, guest Wi-Fi creation, and guest isolation verification are deferred to final acceptance. Do not treat guest or otherwise untrusted clients as trusted in the meantime.

The [4C.2C foundation](#milestone-4c2c--browser-authentication-and-read-only-routes) implements the first browser sessions and read-only routes. [4C.3C](#milestone-4c3c--authenticated-lighting-mutations) uses that foundation for lighting mutations and is complete for the [owner-tested scope](handoff.md#4c3c-verification-closeout). The synthetic probe did not measure the costs of authentication or the eventual dashboard.

## Milestone 4C.0 — Web application assessment

The [web architecture](web-architecture.md) records the installed flash layout, asset delivery, HTTP server comparison, security decisions and implemented `/api/v1` contract. Keep the default partition layout and all lighting operations on the existing worker. Track HTTP requests in flight separately from terminal history; evict the oldest terminal result under pressure so history cannot block lighting. Serial must not consume HTTP results. The HTTP adapter dispatches explicit application routes behind a bounded set of SDK handler registrations.

The assessment did not implement production HTTP or security. Its proposed comparison was carried out by the isolated 4C.1 probe.

## Milestone 4C.1 — Isolated HTTP/HTTPS resource probe

[Complete for the tested scope](handoff.md#milestone-4c1-verification-closeout). The owner verified both synthetic server variants with the real radio implementation and selected ESP-IDF HTTP for V1 on the existing partition layout. The instrumented HTTP build used **1,071,027 bytes of flash**, **53,676 bytes of static RAM**, and had **149,832 bytes of connected idle free heap**. These measurements do not set production resource limits. Server reconnection, long-duration behavior, instrument-measured RF timing, and authentication costs remain open. Next: **4C.2 — authentication and administrator foundation**, using the approved local HTTP model.

## Milestone 4C.2A — Production HTTP server foundation

The Arduino loop publishes the observed station IPv4 to `HttpServer` using a one-slot, latest-wins mailbox. No socket handling or server startup/shutdown runs in the loop or RF worker. A lazy supervisor and the SDK HTTP task run on the Arduino core; SDK calls and request parsing never touch the lighting queue. The listener binds to the station interface and serves port 80. Loss or change of address invalidates the previous generation before teardown. A failed start waits for another station epoch; failed teardown latches HTTP off until reboot, leaving Serial and Wi-Fi recovery independent.

In 4C.2A, the only successful network request was `GET /` with `Host: wavora.local` (optionally `:80`), returning a fixed locked notice. The listener does not advertise an HTTP service record. **Complete for the tested scope:** the [owner closeout](handoff.md#milestone-4c2a-verification-closeout) records the real-radio build, Safari and HTTP checks, memory samples, and deferred verification.

## Milestone 4C.2B — Administrator credential foundation

The USB UART is the administrative trust boundary. A separate bounded input mode consumes one confirmed credential frame before the lighting parser sees any bytes; ordinary Serial commands resume after that frame. A dedicated task on the Arduino core handles USB hashing and NVS, separate from the Arduino loop and RF worker. The `wavora-admin` namespace uses two slots and an explicit active selector so an incomplete staged record cannot authenticate. Version/profile 2 accepts only generated access keys. Old or unknown profiles cannot authenticate or be overwritten. Recovery deliberately needs no previous key for a supported record. The key is returned once over the trusted UART after commit; the client displays it locally, with no encryption or assurance against someone observing the UART. NVS is unencrypted and provides no physical security boundary. There is no HTTP provisioning, rotation, or recovery.

See the [4C.2B closeout](handoff.md#4c2b-generated-access-key-closeout) for owner measurements, confirmed reboot persistence, and outstanding offline, coexistence, superseded-key, and interrupted-write checks. Browser authentication is outside the tested scope.

## Milestone 4C.2C — Browser authentication and read-only routes

The HTTP task reuses the NVS record and `AdminCredentials` verifier. It acquires a non-blocking credential lease after body receipt and holds it through verification and session insertion. The USB worker holds the same mutex for NVS operations. A saved change or storage failure invalidates the session generation; an ambiguous write also locks browser authentication until a subsequent successful USB write or reboot and a fresh valid NVS read. No socket call is made while the mutex is held. A response that races with rotation may carry a now-invalid cookie, but cannot authorize a subsequent request using the old generation.

The HTTP task owns a four-entry RAM session table. The server enforces seven days of inactivity and a 30-day absolute lifetime from sign-in using the 64-bit monotonic ESP timer. The persistent browser cookie has a 30-day maximum age and does not extend the server deadlines. Reboot, logout, credential changes and station-generation changes still invalidate sessions. Tokens and separate CSRF values come from the SDK CTR_DRBG seeded during early boot with the documented SAR entropy source, before Wi-Fi starts. No runtime entropy toggling, weak fallback, RF access, or job admission. The [web contract](web-architecture.md#implemented-4c2c-http-contract) specifies the temporary UI and protected endpoints. See the [handoff](handoff.md#milestone-4c2c--browser-authentication-and-read-only-routes) for limits and remaining hardware validation.

## Milestone 4C.3B — Authenticated read-only REST

The [read-only REST contract](web-architecture.md#implemented-4c3b-read-only-rest-contract) adds device and scene metadata, lighting snapshots, and HTTP job reads. For these routes, the HTTP task releases the credential lease before accessing the worker. The worker copies only the required bounded read view under its existing mutex, then the HTTP task serializes and sends the copy. A response can describe an older complete snapshot if execution advances during a send. Read routes never admit work or consume Serial results.

## Milestone 4C.3C — Authenticated lighting mutations

The HTTP task receives and parses a bounded body without locks, then takes the credential lease and checks current credential generation, session, and CSRF before submitting a typed request. Mutation lock order is credential lease then worker mutex; neither the RF worker nor the Serial scheduler path takes the credential lease while holding the worker mutex. The USB credential writer uses the same lease, so either the admission precedes invalidation or it observes the invalidated session. Both locks are released before any response. A lost response or later credential change does not cancel already admitted work.

Submission-key comparison and insertion share the worker mutex. The fixed-size key moves with each HTTP job through pending, active, and terminal states. A matching request does not allocate another slot or wake the worker. The single worker still owns all execution and publishes results and estimates atomically. See the [API contract](web-architecture.md#implemented-4c3c-lighting-mutations) and [handoff](handoff.md#milestone-4c3c--authenticated-lighting-mutations).

## Milestone 4C.3D.2 — Stable identities and household labels

`DeviceId::Light01`–`Light04` retain ordinals 0–3, the same RF bindings, and the same registry dispatch order. REST uses only `light-01`–`light-04`. [`HouseholdConfig.h`](../firmware/wavora/HouseholdConfig.h) is the single source of editable display names and room metadata. Build-time validation requires exactly one valid row per slot, regardless of source order. The Serial menu and reporting and the REST catalog read display names by ID. The core RF registry, selection masks, estimates and typed jobs do not store household labels.

The six fixed scenes still include all four slots (explicit Off remains Off). No sparse membership, scene configuration, runtime parser, settings endpoints, or filesystem dependency were added. See the [verification and owner test plan](handoff.md#milestone-4c3d2--stable-device-identities-and-household-labels).

**4C.3D.2B — neutral Serial shortcuts:** `1`–`4` select the same four slots in compact and extended commands. `a` remains the all-device shortcut; former device letters are rejected. The compact action byte and extended token positions are unchanged. See the [current Serial grammar](radio-recovery.md#serial-input) and [4C.3D.2B hardware closeout](handoff.md#4c3d2b-hardware-closeout).

## Milestone 4C.3D.3A — Compile-time scene configuration

[`HouseholdConfig.h`](../firmware/wavora/HouseholdConfig.h) is the editable source of scene names and `On`/`Off` targets. [`Scenes.cpp`](../firmware/wavora/Scenes.cpp) validates identities, full key bytes, names, integer brightness in 0–100, and complete device coverage at compile time, then lowers the declarations into the existing `DeviceId`-indexed scene table. Dispatch order, temperature preference, preflight, pacing and result reporting are unchanged. Every scene still names all four devices. Sparse membership is deferred to 4C.3D.3B. **Complete for the owner-tested scope:** the [4C.3D.3A closeout](handoff.md#4c3d3a-hardware-closeout) records the owner's physical check of all six default scenes on production RMT firmware. That check does not establish instrumented RF timing, long-duration reliability, or lamp acknowledgment.

## Milestone 4C.3D.3B — Compile-time sparse scene membership

Each scene declaration may list one to four unique devices. Membership is explicit in the lowered `SceneTarget`: `included` is independent of `on`, so an omitted slot is not treated as Off. Empty scenes, duplicate or unknown IDs, invalid percentages, `bool`/floating brightness, and malformed names or keys fail Verify. Target declaration order still does not change registry dispatch. The six production scenes keep their existing full membership, IDs, REST keys, names, percentages and catalog order. `GET /api/v1/scenes` returns only included targets; the six default full scenes keep the previous four-target output. **Complete for the owner-tested scope:** the [4C.3D.3B closeout](handoff.md#4c3d3b-hardware-closeout) records owner Verify, isolated sparse-fixture hardware checks, production restore, and the unresolved Corner Right Gaming temperature-estimate discrepancy. Those checks do not establish instrumented RF timing, perfect RF reliability, long-duration reliability, or lamp acknowledgment.

**Resync lights** remains a dashboard requirement. It must use the existing explicitly confirmed calibration capabilities and must not be inferred from scene completion. This milestone does not implement resync.

## Milestone 4C.3D.4 — Persistent device enable/disable

Owner-controlled enable flags are stored in NVS namespace `wavora-devices`, separate from `wavora-admin` credentials. The version-1 record is a four-byte blob keyed by stable `DeviceId` ordinals. A missing record is the fresh default: all four lamps enabled, with no boot-time write. Flags survive reboot and a firmware upload that retains NVS. There is no automatic availability detection.

The worker owns the effective flags and is the only writer. Enable, disable and USB recovery are typed jobs on the existing strict FIFO. Configuration jobs do not overtake previously queued lighting jobs. Accepted/pending is not effective: earlier jobs can finish, including RF, before a later disable commits. At execution every lighting path checks the effective flags, and `executeDevice()` refuses RF to a disabled lamp until a later successful re-enable. There is no cancellation or automatic retry.

Disable is not Off and sends no RF. Disable and re-enable both invalidate that lamp’s estimates to unknown. Changing Light04 also forgets the software strip cycle. Individual commands to a disabled lamp fail with `device_disabled`. Master power, selected targets, temperature preference, scenes and calibration skip disabled lamps and report the exclusion. Scene catalog membership is unchanged. Intentional all-disabled group and scene operations complete with exclusions and zero RF.

A confirmed unchanged write leaves the previous effective policy in place. `nvs_open` failure before any write is treated as unchanged. Any `nvs_set_blob` failure is ambiguous unless unchanged storage can be positively established; Espressif documents that `ESP_ERR_NVS_REMOVE_FAILED` can leave the new value written despite the reported error. An ambiguous set, commit or read-back latches `configurationFault` and blocks lighting RF, including jobs already pending in the FIFO. The firmware does not publish the requested flag as persisted, retry the write, erase NVS, or reset credentials. Corrupt, unreadable or unknown-version records also latch the fault and do not silently enable lamps. The RAM fault latch does not itself survive reboot; reboot reloads and validates the persisted record. Normal enable/disable cannot clear a fault. Recovery is USB Serial only: `devices recover confirm` persists an all-disabled record, invalidates every estimate, and sends no RF. The owner must re-enable desired lamps explicitly. Reads remain available. Until the worker has loaded and published settings, Serial and REST report configuration as unavailable rather than the snapshot defaults. Radio faults and settings faults stay distinct. Settings changes do not require a successful RF send and remain available over Serial when radio initialization fails.

**Complete for the owner-tested scope:** the [4C.3D.4 closeout](handoff.md#4c3d4-hardware-closeout) records owner Verify and upload, Serial disable/re-enable, exclusion checks, reboot persistence, authenticated HTTP enable/disable, REST synchronization, all-disabled master/Cozy checks, and sampled runtime metrics. Those checks do not establish instrumented RF timing, NVS power-loss behavior, configuration-fault recovery, or lamp acknowledgment. Resync lights remains a dashboard requirement and must skip disabled lamps.

## Constraints to verify before integration
- **Flash and memory:** embedded assets share the application slot, which is not the total flash capacity. Measure free heap, largest free block, and task stacks with Wi-Fi, concurrent HTTP requests, and RF activity; static compilation figures do not establish runtime headroom. Set budgets from those measurements before expanding the frontend.
- **RF ownership:** one execution path owns the radio and command state. HTTP and Serial use the same bounded request path. Never blindly repeat a relative adjustment. After Direct TX starts, RMT owns GPIO4 until a successful `rmtDeinit()`. If ownership cannot be established, attempt CC1101 standby, latch the transmitter fault, and do not call `pinMode` or `digitalWrite`.
- **Wi-Fi and pulse timing:** The original software-timed transmitter showed intermittent physical misses with Wi-Fi enabled. The isolated RMT prototype passed the owner's short A/B/A checks without reported misses. Compare physical pulse timing and long-duration lamp response with Wi-Fi off, idle, and under load before treating the networked build as fully characterized. Host mock traces do not prove on-air timing.
- **Local access:** follow the [authenticated local access requirements](#authenticated-local-access). Serve only on the intended LAN interface, validate lighting requests, and reject arbitrary RF input. Same-origin hosting is not access control.

## Milestones
1. Repository bootstrap/import: inspect files, preserve verified local sketches byte-for-byte, documentation, .gitignore, README, no application scaffolding yet, choose license with owner. No changing or flashing code.
2. **Modular firmware — complete:** preserved the legacy snapshots, added modular RF and Serial handling, and passed host regression tests, Arduino IDE Verify, and [owner-reported physical command checks](handoff.md#milestone-2-physical-verification). This does not establish instrument-measured pulse timing, long-duration reliability, or lamp acknowledgment.
3. **Lighting control — complete:** 3A (capabilities and estimates), 3B (normalized planning), 3C (individual calibration and execution), 3D (selected-device targets), 3E.1 (fixed lighting scenes), and 3E.2 (independent temperature switching). The [3E.2 closeout](handoff.md#milestone-3e2-verification-closeout) records host regressions, owner IDE Verify, owner-reported functional checks, and independent simulated tests. Those checks do not establish measured RF timing, actual light output, wall-clock duration, or lamp acknowledgment.
4. **4A — request scheduling and execution isolation — complete.** 4A.1 delivered typed requests and bounded scheduling; 4A.2 integrated the ESP32 worker and asynchronous Serial. The [4A.2 closeout](handoff.md#milestone-4a2-verification-closeout) records owner Verify, reported functional checks, sampled runtime metrics, and independent scheduler simulation. Full integration ASan coverage remains open. UI mock work remains planned.
5. **4B — Wi-Fi and local discovery — complete for the tested scope.** See the closeouts for [4B.1 connectivity](handoff.md#milestone-4b1-verification-closeout), [4B.2 reconnection](handoff.md#milestone-4b2-verification-closeout), and [4B.3 mDNS discovery](handoff.md#milestone-4b3-verification-closeout). Deferred physical checks carry forward to integration testing.
6. **4C — authenticated local HTTP/REST API.** [4C.0 assessment](web-architecture.md), [4C.1 resource probe](#milestone-4c1--isolated-httphttps-resource-probe), and [4C.2 authentication and administrator foundation](handoff.md#4c2c-owner-verification-closeout), through 4C.2C, are complete for the tested scope. [4C.3A transport-aware scheduling](handoff.md#4c3a-verification-closeout), [4C.3B read-only REST](handoff.md#4c3b-verification-closeout), and [4C.3C mutations](handoff.md#4c3c-verification-closeout) are also complete for the tested scope. [4C.3D.2](handoff.md#4c3d2-hardware-closeout) and [4C.3D.2B](handoff.md#4c3d2b-hardware-closeout) are complete for the owner-tested scope. [4C.3D.3A](handoff.md#4c3d3a-hardware-closeout) moves scene definitions into compile-time configuration and is complete for the owner-tested scope. [4C.3D.3B](handoff.md#4c3d3b-hardware-closeout) adds compile-time sparse scene membership and is complete for the owner-tested scope. [4C.3D.4](handoff.md#4c3d4-hardware-closeout) persistent device enable/disable is complete for the owner-tested scope. The [RMT transmitter](handoff.md#rmt-verification-closeout) is complete for the owner-tested scope.
7. CI and public GitHub polish: clean build from clone, documentation, license chosen by owner, check credentials/privacy, confirm before pushing or publishing.

No custom scenes, automatic device learning, schedules, physical remote or PCB design for initial release. Do not create advanced features just because they appear in a roadmap.
